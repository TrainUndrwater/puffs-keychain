#!/usr/bin/env python3
"""
Puffs mail: saves email drafts to your mail accounts. The one thing it can
send is a picture you asked for, to you or to people on your own list
(send_picture; the rules are in puffs_picture.py). Everything else is a draft.
A picture to someone on the list goes over SMTP (smtp_picture) with the
Fastmail app password puffs_caldav.py keeps in the Keychain (27 Dec);
nothing else here uses that password. The mail logins below never send.

Used by puffs_tools.py for the draft_email tool. You can list several
accounts (Gmail and Fastmail, as many as you like) and say which one a
draft is from: "draft a reply to Dana from my work email". Each draft
exists once: a revision replaces it in place, and moving it to another
account deletes it from the first.

Accounts live in ~/.config/puffs/config.json, never in the repo:

    "mail_accounts": [
      {"name": "personal", "provider": "gmail",    "address": "you@example.com"},
      {"name": "work",     "provider": "fastmail", "address": "you@example.org",
       "token": "<Fastmail API token>"}
    ],
    "mail_default": "personal"

Gmail sign-in (once per Gmail account, see companion/README.md for the
Google Cloud steps):

    python3 puffs_mail.py login personal
    python3 puffs_mail.py check            # every account, no draft made

Secrets can live in the macOS Keychain instead of the file: write
"keychain" as the token or app_password, and store the real value with

    python3 puffs_mail.py keychain-set <account name>

(one Keychain item per account, service "puffs-mail"). The bridge reads it
with /usr/bin/security when it starts; nothing is printed.

Gmail uses only the gmail.compose permission (make and change drafts).
Its sign-in token is stored in ~/.config/puffs/gmail-<name>.json, readable
only by you. No packages needed: Python's standard library does it all.
"""
from __future__ import annotations

import argparse
import base64
import datetime as dt
import email.message
import email.policy
import email.utils
import hashlib
import http.server
import json
import os
import re
import getpass
import secrets
import smtplib
import ssl
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
import zoneinfo
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import puffs_secrets  # noqa: E402  (sign-ins in the Keychain once migrated)

CONFIG_DIR = Path.home() / ".config" / "puffs"
CONFIG_PATH = CONFIG_DIR / "config.json"
GMAIL_CLIENT = CONFIG_DIR / "gmail-client.json"   # the OAuth client you download from Google Cloud
GMAIL_SCOPE = "https://www.googleapis.com/auth/gmail.compose"
GMAIL_API = "https://gmail.googleapis.com/gmail/v1/users/me"
GOOGLE_AUTH = "https://accounts.google.com/o/oauth2/v2/auth"
GOOGLE_TOKEN = "https://oauth2.googleapis.com/token"


class MailError(Exception):
    """A problem to tell Claude (and so the user) in a few plain words."""


class CantSend(MailError):
    """It couldn't be sent, and nothing has gone: a draft instead."""


class OverLimit(CantSend):
    """Today's sends are used up (or can't be counted): a draft, with the reason said to the user."""


class NotConfirmed(Exception):
    """The line dropped once the message was on its way: it may or may not have gone. Never retried, never called sent."""


# ------------------------------------------------------------------ Keychain

KEYCHAIN_SERVICE = "puffs-mail"
KEYCHAIN_MARK = "keychain"      # the config value that means "look in the Keychain"
SECURITY = "/usr/bin/security"
_keychain_cache: dict[str, str] = {}


def keychain_get(account: str) -> str:
    """The secret stored for one mail account, from the login Keychain."""
    if account not in _keychain_cache:
        r = subprocess.run([SECURITY, "find-generic-password", "-s", KEYCHAIN_SERVICE, "-a", account, "-w"],
                           capture_output=True, text=True, timeout=15)
        if r.returncode != 0 or not r.stdout.strip():
            raise MailError(f"no Keychain item for mail account {account}: run "
                            f"python3 puffs_mail.py keychain-set {account}")
        _keychain_cache[account] = r.stdout.rstrip("\n")
    return _keychain_cache[account]


def keychain_set(account: str, secret: str) -> None:
    """Stores (or replaces) one account's secret. The value goes to `security`
    on its standard input, never on a command line other programs can see."""
    if not secret or any(c in secret for c in "\"\\\n\r"):
        raise MailError("that secret is empty or has characters the Keychain helper can't take")
    cmd = f'add-generic-password -U -s {KEYCHAIN_SERVICE} -a "{account}" -l "Puffs mail: {account}" -w "{secret}"\n'
    r = subprocess.run([SECURITY, "-i"], input=cmd, capture_output=True, text=True, timeout=15)
    if r.returncode != 0 or "error" in (r.stderr or "").lower():
        raise MailError(f"the Keychain didn't take the secret for {account}")
    _keychain_cache.pop(account, None)


def _secret(a: dict, field: str) -> str:
    v = a.get(field) or ""
    return keychain_get(a["name"]) if v == KEYCHAIN_MARK else v


def _http(url: str, data=None, headers=None, method=None, form=False, timeout=15):
    if data is not None:
        data = urllib.parse.urlencode(data).encode() if form else json.dumps(data).encode()
    h = {"Content-Type": "application/x-www-form-urlencoded" if form else "application/json", **(headers or {})}
    req = urllib.request.Request(url, data=data, headers=h, method=method)
    with urllib.request.urlopen(req, timeout=timeout) as r:
        body = r.read()
    return json.loads(body) if body else {}


def _post_bytes(url: str, data: bytes, kind: str, headers: dict, timeout=45) -> dict:
    req = urllib.request.Request(url, data=data, headers={"Content-Type": kind, **headers}, method="POST")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read())


def picture_message(frm: str, to: list[str], subject: str, body: str, file: tuple) -> email.message.EmailMessage:
    name, kind, data = file
    m = email.message.EmailMessage()
    if frm:
        m["From"] = frm
    if to:
        m["To"] = ", ".join(to)
    m["Subject"] = subject
    m["Date"] = email.utils.formatdate(localtime=True)
    m["Message-ID"] = email.utils.make_msgid(domain="puffs.local")
    m.set_content(body)
    main, sub = kind.split("/", 1)
    m.add_attachment(data, maintype=main, subtype=sub, filename=name)
    return m


SMTP_HOST, SMTP_PORT = "smtp.fastmail.com", 465

# At most 10 real picture sends a Pacific day, counted before the message goes, so an unconfirmed one counts too.
# A count that can't be read or written is a draft, never a free pass (27 Dec).
SENDS_PATH = CONFIG_DIR / "picture-sends.json"
SENDS_A_DAY = 10
PACIFIC = zoneinfo.ZoneInfo("America/Los_Angeles")


def _now() -> dt.datetime:
    return dt.datetime.now(PACIFIC)


def send_limit() -> tuple[str, int]:
    """Today's Pacific date and the sends so far. OverLimit when they're used up or the count can't be read."""
    day = _now().astimezone(PACIFIC).date().isoformat()
    try:
        st = json.loads(SENDS_PATH.read_text())
        if not isinstance(st, dict) or not isinstance(st.get("day"), str) or type(st.get("sent")) is not int:
            raise ValueError("bad shape")
        n = st["sent"] if st["day"] == day else 0
    except FileNotFoundError:
        n = 0
    except (OSError, ValueError):
        raise OverLimit("Puffs can't read its count of today's sends, so it isn't sending any") from None
    if n >= SENDS_A_DAY:
        raise OverLimit(f"Puffs has already sent {SENDS_A_DAY} pictures today, its daily limit")
    return day, n


def count_send() -> None:
    """Takes one of today's sends, before the message goes. OverLimit if there isn't one or it can't be written down."""
    day, n = send_limit()
    try:
        write_private(SENDS_PATH, {"day": day, "sent": n + 1})
    except OSError:
        raise OverLimit("Puffs can't write down its count of today's sends, so it isn't sending any") from None


def smtp_picture(cfg: dict, address: str, subject: str, body: str, file: tuple) -> tuple[bytes, str]:
    """The only place Puffs really sends mail: one picture, to one person on the owner's list, from the owner's address.
    Returns the message as sent and its Message-ID. CantSend: nothing has gone. NotConfirmed: it may have."""
    import puffs_caldav
    import puffs_picture
    me, to = puffs_picture.owner(cfg), str(address or "").strip()

    def gate():
        if not me or to.lower() == me.lower() or not puffs_picture.may_send(cfg, to):
            raise CantSend("not someone Puffs may send to")
    gate()                                       # not even a connection for anyone else
    send_limit()                                 # nor once today's sends are used up
    login = puffs_caldav.sign_in(puffs_secrets)
    if not login:
        raise CantSend("no Fastmail app password in the Keychain")
    msg = picture_message(me, [to], subject, body, file)
    raw = msg.as_bytes(policy=email.policy.SMTP.clone(cte_type="7bit"))
    server = None
    try:
        try:
            server = smtplib.SMTP_SSL(SMTP_HOST, SMTP_PORT, timeout=20, context=ssl.create_default_context())
            server.login(*login)
            gate()
            for code, _ in (server.mail(me), server.rcpt(to)):
                if code not in (250, 251):
                    raise CantSend(f"Fastmail refused it ({code})")
        except smtplib.SMTPAuthenticationError:
            raise CantSend("Fastmail refused the app password") from None
        except (smtplib.SMTPException, OSError) as e:
            raise CantSend(f"Fastmail's mail server couldn't be used ({type(e).__name__})") from None
        count_send()                             # counted now, so it stays counted however DATA ends
        try:
            code, _ = server.data(raw)
        except smtplib.SMTPDataError as e:       # refused before any of the message went
            raise CantSend(f"Fastmail refused it ({e.smtp_code})") from None
        except (smtplib.SMTPException, OSError) as e:
            server.close()
            raise NotConfirmed(type(e).__name__) from None
        if code != 250:
            raise CantSend(f"Fastmail refused it ({code})")
        return raw, msg["Message-ID"]
    finally:
        if server is not None:
            try:
                server.quit()
            except (smtplib.SMTPException, OSError):
                server.close()


def write_private(path: Path, obj: dict) -> None:
    """Writes a JSON file only you can read (0600), in a folder only you can open."""
    path.parent.mkdir(parents=True, exist_ok=True)
    os.chmod(path.parent, 0o700)
    tmp = path.with_suffix(".tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump(obj, f, indent=2)
    os.replace(tmp, path)


# ------------------------------------------------------------------ Fastmail

class Fastmail:
    """Saves drafts to Fastmail's Drafts folder over JMAP. Never sends."""

    SESSION = "https://api.fastmail.com/jmap/session"
    USING = ["urn:ietf:params:jmap:core", "urn:ietf:params:jmap:mail", "urn:ietf:params:jmap:submission"]

    def __init__(self, token: str, address: str = ""):
        self.token, self.address = token, address
        self._s = None

    def _req(self, url: str, payload=None) -> dict:
        return _http(url, payload, {"Authorization": f"Bearer {self.token}"})

    def _session(self) -> dict:
        if self._s is None:
            s = self._req(self.SESSION)
            acct = s["primaryAccounts"]["urn:ietf:params:jmap:mail"]
            # A drafts-only token (Email scope, no sending) has no submission
            # capability; asking for it gets a 403, so only use what's offered.
            self._using = [u for u in self.USING if u in s.get("capabilities", {})]
            calls = [["Mailbox/query", {"accountId": acct, "filter": {"role": "drafts"}}, "m"]]
            if "urn:ietf:params:jmap:submission" in self._using:
                calls.append(["Identity/get", {"accountId": acct}, "i"])
            r = self._call(s["apiUrl"], calls)
            idents = (r.get("i") or {}).get("list") or []
            ident = next((i for i in idents if i["email"].lower() == self.address.lower()),
                         idents[0] if idents else {"name": "", "email": self.address or s.get("username", "")})
            self._s = {"api": s["apiUrl"], "acct": acct, "drafts": r["m"]["ids"][0], "upload": s.get("uploadUrl") or "",
                       "from": {"name": ident.get("name") or "", "email": ident["email"]}}
        return self._s

    def _call(self, api: str, calls: list) -> dict:
        out = self._req(api, {"using": getattr(self, "_using", None) or self.USING, "methodCalls": calls})
        res = {}
        for name, args, tag in out["methodResponses"]:
            if name == "error":
                raise MailError(f"Fastmail said: {args.get('type')}")
            res[tag] = args
        return res

    def save(self, to: list[str], subject: str, body: str, replace_id: str = "") -> str:
        """Creates the draft (replacing the old one, since JMAP mail can't be
        edited in place) and returns its new id."""
        s = self._session()
        mail = {"mailboxIds": {s["drafts"]: True}, "keywords": {"$draft": True, "$seen": True},
                "from": [s["from"]], "to": [{"email": a} for a in to], "subject": subject,
                "bodyValues": {"b": {"value": body}}, "textBody": [{"partId": "b", "type": "text/plain"}]}
        args = {"accountId": s["acct"], "create": {"d": mail}}
        if replace_id:
            args["destroy"] = [replace_id]
        r = self._call(s["api"], [["Email/set", args, "e"]])["e"]
        if "d" not in (r.get("created") or {}):
            raise MailError("Fastmail didn't take the draft")
        return r["created"]["d"]["id"]

    def _upload(self, s: dict, data: bytes, kind: str) -> str:
        return _post_bytes(s["upload"].replace("{accountId}", urllib.parse.quote(s["acct"])), data, kind,
                           {"Authorization": f"Bearer {self.token}"})["blobId"]

    def _folder(self, s: dict, role: str) -> str:
        ids = self._call(s["api"], [["Mailbox/query", {"accountId": s["acct"], "filter": {"role": role}}, "q"]])["q"]["ids"]
        if not ids:
            raise MailError("Fastmail's folders couldn't be found")
        return ids[0]

    def picture(self, to: list[str], subject: str, body: str, file: tuple, how: str) -> None:
        """An email with one picture. how: "draft", or "inbox" (to yourself: put straight in your own Inbox, so
        nothing is sent). This login never sends: that is smtp_picture."""
        s = self._session()
        name, kind, data = file
        blob = self._upload(s, data, kind)
        box = self._folder(s, "inbox") if how == "inbox" else s["drafts"]
        mail = {"mailboxIds": {box: True}, "keywords": {} if how == "inbox" else {"$draft": True, "$seen": True},
                "from": [s["from"]], "to": [{"email": a} for a in to], "subject": subject,
                "bodyValues": {"b": {"value": body}}, "textBody": [{"partId": "b", "type": "text/plain"}],
                "attachments": [{"blobId": blob, "type": kind, "name": name, "disposition": "attachment"}]}
        r = self._call(s["api"], [["Email/set", {"accountId": s["acct"], "create": {"d": mail}}, "e"]])["e"]
        if "d" not in (r.get("created") or {}):
            raise MailError("Fastmail didn't take the picture")

    def sent_copy(self, raw: bytes, message_id: str) -> None:
        """The mail that just went, in the Sent folder. Fastmail files one itself only when "save a copy" is ticked for
        that sending identity, so look for this Message-ID there first."""
        s = self._session()
        sent = self._folder(s, "sent")
        try:
            there = self._call(s["api"], [["Email/query", {"accountId": s["acct"], "limit": 1, "filter": {
                "inMailbox": sent, "header": ["Message-ID", message_id]}}, "q"]])["q"]["ids"]
        except MailError:
            there = []
        if there:
            return
        r = self._call(s["api"], [["Email/import", {"accountId": s["acct"], "emails": {"c": {
            "blobId": self._upload(s, raw, "message/rfc822"), "mailboxIds": {sent: True}, "keywords": {"$seen": True}}}}, "e"]])["e"]
        if "c" not in (r.get("created") or {}):
            raise MailError("Fastmail didn't take the copy")

    def delete(self, draft_id: str) -> None:
        s = self._session()
        self._call(s["api"], [["Email/set", {"accountId": s["acct"], "destroy": [draft_id]}, "e"]])

    def whoami(self) -> str:
        return self._session()["from"]["email"]


# ------------------------------------------------------------------ Gmail

def gmail_client(path: Path = GMAIL_CLIENT) -> dict:
    try:
        c = puffs_secrets.load_json(Path(path))   # the file, or the Keychain item it points to
    except (OSError, ValueError, puffs_secrets.SecretError):
        raise MailError(f"no Gmail OAuth client at {path} (see companion/README.md)")
    c = c.get("installed") or c.get("web") or c
    if not c.get("client_id"):
        raise MailError(f"{path} isn't a Google OAuth client file")
    return c


class Gmail:
    """Saves drafts to Gmail through the Gmail API (gmail.compose only). Never sends."""

    def __init__(self, address: str, token_file: Path, client_file: Path = GMAIL_CLIENT):
        self.address = address
        self.token_file = Path(token_file).expanduser()
        self.client_file = Path(client_file).expanduser()
        self._tok = None

    # ---- sign-in token
    def _token(self) -> str:
        if self._tok is None:
            try:
                self._tok = puffs_secrets.load_json(self.token_file)
            except (OSError, ValueError, puffs_secrets.SecretError):
                raise MailError(f"Gmail {self.address or ''} isn't signed in. Run puffs_mail.py login")
        if self._tok.get("access_token") and self._tok.get("expiry", 0) > time.time() + 60:
            return self._tok["access_token"]
        c = gmail_client(self.client_file)
        try:
            r = _http(GOOGLE_TOKEN, {"client_id": c["client_id"], "client_secret": c.get("client_secret", ""),
                                     "refresh_token": self._tok.get("refresh_token", ""),
                                     "grant_type": "refresh_token"}, form=True)
        except urllib.error.HTTPError as e:
            if e.code in (400, 401):
                raise MailError("Gmail sign-in expired. Run puffs_mail.py login again")
            raise
        self._tok.update(access_token=r["access_token"], expiry=time.time() + int(r.get("expires_in", 3600)))
        if r.get("refresh_token"):   # Google rarely sends a new one; when it does it must be kept
            self._tok["refresh_token"] = r["refresh_token"]
        puffs_secrets.save_refreshed(self.token_file, self._tok, write_private)
        return self._tok["access_token"]

    def _api(self, path: str, data=None, method=None) -> dict:
        return _http(GMAIL_API + path, data, {"Authorization": f"Bearer {self._token()}"}, method=method)

    # ---- drafts
    def _raw(self, to: list[str], subject: str, body: str) -> str:
        m = email.message.EmailMessage()
        if self.address:
            m["From"] = self.address
        if to:
            m["To"] = ", ".join(to)
        m["Subject"] = subject
        m["Date"] = email.utils.formatdate(localtime=True)
        m.set_content(body)
        return base64.urlsafe_b64encode(m.as_bytes()).decode()

    def save(self, to: list[str], subject: str, body: str, replace_id: str = "") -> str:
        """Updates the draft in place (Gmail keeps the same draft id), or
        creates it. Returns the draft id."""
        msg = {"message": {"raw": self._raw(to, subject, body)}}
        if replace_id:
            try:
                return self._api(f"/drafts/{replace_id}", {"id": replace_id, **msg}, "PUT")["id"]
            except urllib.error.HTTPError as e:
                if e.code != 404:    # deleted in Gmail meanwhile: make a fresh one
                    raise
        return self._api("/drafts", msg, "POST")["id"]

    def picture(self, to: list[str], subject: str, body: str, file: tuple, how: str) -> None:
        if how != "draft":
            raise CantSend("Puffs can't put mail in this inbox")
        raw = base64.urlsafe_b64encode(picture_message(self.address, to, subject, body, file).as_bytes()).decode()
        self._api("/drafts", {"message": {"raw": raw}}, "POST")

    def delete(self, draft_id: str) -> None:
        try:
            self._api(f"/drafts/{draft_id}", method="DELETE")
        except urllib.error.HTTPError as e:
            if e.code != 404:
                raise

    def whoami(self) -> str:
        return self._api("/profile")["emailAddress"]


class GmailImap:
    """Saves drafts to Gmail over IMAP with an app password (no Google Cloud
    app needed). Never sends: it only appends to, and removes from, Drafts.
    Note: an app password opens the whole mailbox, unlike gmail.compose."""

    HOST = "imap.gmail.com"

    def __init__(self, address: str, app_password: str):
        self.address, self.password = address, app_password.replace(" ", "")
        self._drafts = None

    def _conn(self):
        import imaplib
        try:
            try:
                c = imaplib.IMAP4_SSL(self.HOST, timeout=15)
            except OSError:   # TimeoutError now and then (10-11 Dec): once more before giving up
                time.sleep(2)
                c = imaplib.IMAP4_SSL(self.HOST, timeout=15)
            c.login(self.address, self.password)
        except imaplib.IMAP4.error:
            raise MailError(f"Gmail {self.address} turned down the app password; make a new one")
        if self._drafts is None:
            typ, rows = c.list()
            for r in rows or []:
                line = r.decode(errors="replace")
                if "\\Drafts" in line:
                    self._drafts = line.rsplit(' "/" ', 1)[-1].strip()
                    break
            self._drafts = self._drafts or '"[Gmail]/Drafts"'
        return c

    def _remove(self, c, msg_id: str) -> None:
        c.select(self._drafts)
        typ, data = c.search(None, "HEADER", "Message-ID", f'"{msg_id}"')
        for n in (data[0].split() if data and data[0] else []):
            c.store(n, "+FLAGS", "\\Deleted")
        c.expunge()

    def save(self, to: list[str], subject: str, body: str, replace_id: str = "") -> str:
        """Gmail drafts can't be edited over IMAP, so a revision is a new
        draft that replaces the old one. Returns the draft's Message-ID."""
        import imaplib
        m = email.message.EmailMessage()
        m["From"] = self.address
        if to:
            m["To"] = ", ".join(to)
        m["Subject"] = subject
        m["Date"] = email.utils.formatdate(localtime=True)
        mid = email.utils.make_msgid(domain="puffs.local")
        m["Message-ID"] = mid
        m.set_content(body)
        c = self._conn()
        try:
            typ, _ = c.append(self._drafts, "(\\Draft \\Seen)", imaplib.Time2Internaldate(time.time()),
                              m.as_bytes())
            if typ != "OK":
                raise MailError("Gmail didn't take the draft")
            if replace_id:
                self._remove(c, replace_id)
        finally:
            try:
                c.logout()
            except Exception:
                pass
        return mid

    def picture(self, to: list[str], subject: str, body: str, file: tuple, how: str) -> None:
        import imaplib
        c = self._conn()
        try:
            box, flags = ("INBOX", None) if how == "inbox" else (self._drafts, "(\\Draft \\Seen)")
            typ, _ = c.append(box, flags, imaplib.Time2Internaldate(time.time()),
                              picture_message(self.address, to, subject, body, file).as_bytes())
            if typ != "OK":
                raise MailError("Gmail didn't take the picture")
        finally:
            try:
                c.logout()
            except Exception:
                pass

    def delete(self, draft_id: str) -> None:
        c = self._conn()
        try:
            self._remove(c, draft_id)
        finally:
            c.logout()

    def whoami(self) -> str:
        self._conn().logout()
        return self.address


def gmail_login(address: str, token_file: Path, client_file: Path = GMAIL_CLIENT,
                open_browser=webbrowser.open) -> str:
    """Installed-app OAuth with PKCE on a one-shot 127.0.0.1 listener.
    Returns the address that signed in."""
    c = gmail_client(client_file)
    verifier = secrets.token_urlsafe(64)
    state = secrets.token_urlsafe(16)
    got = {}

    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            q = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
            if q.get("state", [""])[0] == state:
                got.update({k: v[0] for k, v in q.items()})
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=utf-8")
            self.end_headers()
            self.wfile.write(b"Puffs: done, you can close this tab." if "code" in got
                             else b"Puffs: sign-in didn't finish. Check the terminal.")

        def log_message(self, *a):
            pass

    srv = http.server.HTTPServer(("127.0.0.1", 0), H)
    redirect = f"http://127.0.0.1:{srv.server_port}"
    params = {"client_id": c["client_id"], "redirect_uri": redirect, "response_type": "code",
              "scope": GMAIL_SCOPE, "access_type": "offline", "prompt": "consent", "state": state,
              "code_challenge": base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest())
              .decode().rstrip("="), "code_challenge_method": "S256"}
    if address:
        params["login_hint"] = address
    url = GOOGLE_AUTH + "?" + urllib.parse.urlencode(params)
    print(f"Opening Google sign-in{' for ' + address if address else ''}. If no browser opens, visit:\n{url}\n")
    open_browser(url)
    srv.timeout = 300
    deadline = time.time() + 300
    while "code" not in got and "error" not in got and time.time() < deadline:
        srv.handle_request()
    srv.server_close()
    if "code" not in got:
        raise MailError(f"sign-in didn't finish ({got.get('error', 'timed out')})")
    r = _http(GOOGLE_TOKEN, {"client_id": c["client_id"], "client_secret": c.get("client_secret", ""),
                             "code": got["code"], "code_verifier": verifier, "redirect_uri": redirect,
                             "grant_type": "authorization_code"}, form=True)
    if "refresh_token" not in r:
        raise MailError("Google sent no refresh token; remove Puffs at myaccount.google.com/permissions and retry")
    tok = {"refresh_token": r["refresh_token"], "access_token": r["access_token"],
           "expiry": time.time() + int(r.get("expires_in", 3600)), "scope": r.get("scope", "")}
    who = _http(GMAIL_API + "/profile", headers={"Authorization": f"Bearer {tok['access_token']}"})["emailAddress"]
    if address and who.lower() != address.lower():
        raise MailError(f"you signed in as {who}, but this account is {address}. Nothing saved; try again")
    tok["address"], tok["saved"] = who, dt.datetime.now().isoformat(timespec="seconds")
    puffs_secrets.save_json(Path(token_file).expanduser(), tok, write_private)
    return who


# ------------------------------------------------------------------ accounts

def account_list(cfg: dict) -> list[dict]:
    """The configured accounts, normalised. The old single-Fastmail settings
    ("mail_drafts": "fastmail" + "fastmail_token") still work."""
    accts = cfg.get("mail_accounts") or []
    if not accts and cfg.get("mail_drafts") == "fastmail" and cfg.get("fastmail_token"):
        accts = [{"name": "fastmail", "provider": "fastmail", "token": cfg["fastmail_token"]}]
    out = []
    for a in accts:
        if not isinstance(a, dict) or a.get("provider") not in ("gmail", "fastmail"):
            continue
        name = str(a.get("name") or a.get("address") or a["provider"]).strip()
        out.append({**a, "name": name, "address": str(a.get("address") or "").strip()})
    return out


class Mailboxes:
    """Every configured mail account, by name."""

    def __init__(self, cfg: dict):
        self.accounts = account_list(cfg)
        client = Path(cfg.get("gmail_client") or GMAIL_CLIENT).expanduser()
        self.backends = {}
        for a in self.accounts:
            try:
                if a["provider"] == "gmail" and a.get("app_password"):
                    self.backends[a["name"]] = GmailImap(a["address"], _secret(a, "app_password"))
                elif a["provider"] == "gmail":
                    tf = a.get("token_file") or CONFIG_DIR / f"gmail-{re.sub(r'[^a-z0-9]+', '-', a['name'].lower())}.json"
                    self.backends[a["name"]] = Gmail(a["address"], tf, client)
                elif a.get("token"):
                    self.backends[a["name"]] = Fastmail(_secret(a, "token"), a["address"])
            except (MailError, OSError, subprocess.SubprocessError) as e:
                # one account's missing secret must not take the others (or the bridge) down
                print(f"mail: skipping {a['name']}: {e}", file=sys.stderr)
        names = [a["name"] for a in self.accounts if a["name"] in self.backends]
        d = cfg.get("mail_default") or ""
        self.default = next((n for n in names if n.lower() == d.lower() or
                             self._addr(n).lower() == d.lower()), names[0] if names else "")

    def __bool__(self):
        return bool(self.backends)

    def _addr(self, name: str) -> str:
        return next((a["address"] for a in self.accounts if a["name"] == name), "")

    def _aliases(self, name: str) -> list:
        a = next((a for a in self.accounts if a["name"] == name), {})
        return [str(x).strip().lower() for x in a.get("aliases") or []]

    def resolve(self, what: str = "") -> str:
        """An account name from a name, an address or a piece of one ("example.com")."""
        w = (what or "").strip().lower()
        if not w:
            return self.default
        for n in self.backends:
            if w in (n.lower(), self._addr(n).lower()) or w in self._aliases(n):
                return n
        hits = [n for n in self.backends if w in n.lower() or (self._addr(n) and w in self._addr(n).lower())]
        if len(hits) == 1:
            return hits[0]
        raise MailError(f"no single mail account matches {what!r}; accounts: {', '.join(self.backends)}")

    def describe(self) -> str:
        return "; ".join(f"{n} ({self._addr(n) or 'address not set'}"
                         f"{', default' if n == self.default else ''})" for n in self.backends)

    def get(self, name: str):
        return self.backends[name]

    def send_picture(self, cfg: dict, address: str, send: bool, subject: str, body: str, file: tuple) -> str:
        """Returns what really happened: "inbox" (yours), "sent" or "draft". Whatever the caller says, nothing is sent
        to an address that isn't on the owner's list (smtp_picture checks again itself). NotConfirmed: it may have gone."""
        import puffs_picture
        self.why = ""                            # why the last one is a draft, when the user should hear it
        me = puffs_picture.owner(cfg).lower()
        name = next((n for n in self.backends if me and self._addr(n).lower() == me), self.default)   # from the owner's own address
        box = self.get(name)
        to = [address] if address else []
        if send and puffs_picture.may_send(cfg, address):
            try:
                if address.strip().lower() == me:
                    if self._addr(name).lower() == me:
                        box.picture(to, subject, body, file, "inbox")
                        return "inbox"
                else:
                    raw, message_id = smtp_picture(cfg, address, subject, body, file)
                    try:
                        if isinstance(box, Fastmail):
                            box.sent_copy(raw, message_id)
                    except Exception as e:       # it has gone all the same
                        print(f"mail: a sent picture's copy isn't in Sent ({type(e).__name__})", file=sys.stderr)
                    return "sent"
            except CantSend as e:                # said as a draft, never as sent
                if isinstance(e, OverLimit):
                    self.why = str(e)
                print(f"mail: picture kept as a draft: {e}", file=sys.stderr)
        box.picture(to, subject, body, file, "draft")
        return "draft"


# ------------------------------------------------------------------ command line

def main(argv=None) -> int:
    p = argparse.ArgumentParser(description="Sign Puffs in to your mail accounts (drafts only).")
    p.add_argument("--config", default=str(CONFIG_PATH))
    sub = p.add_subparsers(dest="cmd", required=True)
    lg = sub.add_parser("login", help="sign in to a Gmail account")
    lg.add_argument("account", help="the account's name (or address) from mail_accounts")
    sub.add_parser("check", help="show each account and whether it's signed in")
    ks = sub.add_parser("keychain-set", help="store an account's token or app password in the macOS Keychain")
    ks.add_argument("account", help="the account's name from mail_accounts")
    args = p.parse_args(argv)
    if args.cmd == "keychain-set":
        try:
            keychain_set(args.account, getpass.getpass(f"Paste the secret for {args.account} (it won't show), then Return: ").strip())
        except MailError as e:
            print(e, file=sys.stderr)
            return 1
        print(f"Saved in the Keychain. In config.json, set that account's token or app_password to \"{KEYCHAIN_MARK}\".")
        return 0
    try:
        cfg = json.loads(Path(args.config).expanduser().read_text())
    except (OSError, ValueError) as e:
        print(f"Couldn't read {args.config}: {e}", file=sys.stderr)
        return 2
    boxes = Mailboxes(cfg)
    if not boxes:
        print("No mail accounts in the config yet. Add \"mail_accounts\" (see companion/README.md).")
        return 1
    try:
        if args.cmd == "login":
            name = boxes.resolve(args.account)
            box = boxes.get(name)
            if isinstance(box, GmailImap):
                print(f"{name} uses an app password, no sign-in needed.")
                return 0
            if not isinstance(box, Gmail):
                print(f"{name} is Fastmail: it uses its API token, no sign-in needed.")
                return 0
            print(f"Signed in to {name} as {gmail_login(box.address, box.token_file, box.client_file)}. "
                  "Puffs can now save drafts there (never send).")
            return 0
        bad = 0
        for name in boxes.backends:
            try:
                print(f"  {name}: ok, {boxes.get(name).whoami()}{'  (default)' if name == boxes.default else ''}")
            except (MailError, OSError, KeyError, ValueError) as e:
                bad += 1
                print(f"  {name}: {e}")
        return 1 if bad else 0
    except MailError as e:
        print(e, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
