"""Talk to Puffs live from this Mac: a page in your browser, this Mac's microphone and speaker.

    companion/.venv/bin/python companion/puffs_live_mac.py

The pilot for live voice before the keychain has it (owner, 21 Dec 2026). The page only talks to this
program, on this Mac; this program talks to OpenAI, and the key never reaches the page. The browser
takes the speaker's sound out of the microphone. Nothing is recorded or saved.
"""
from __future__ import annotations

import base64
import http.server
import json
import queue
import secrets
import sys
import threading
import webbrowser
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import puffs_live  # noqa: E402

CONFIG = Path("~/.config/puffs/config.json").expanduser()

MIC = """class Mic extends AudioWorkletProcessor{
constructor(){super();this.a=new Int16Array(640);this.n=0}
process(i){const x=i[0][0];if(x)for(const v of x){this.a[this.n++]=Math.max(-1,Math.min(1,v))*32767;
if(this.n==640){this.port.postMessage(this.a.buffer.slice(0));this.n=0}}return true}}
registerProcessor('mic',Mic)"""

PAGE = """<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<title>Talk to Puffs</title><style nonce="NONCE">
body{background:#000;color:#fff;font:18px/1.5 -apple-system,system-ui,sans-serif;max-width:620px;margin:0 auto;padding:48px 24px}
h1{font-size:28px;margin:0 0 4px}#state{color:#aaa;min-height:27px;margin:0 0 24px}
button{font:inherit;font-weight:600;padding:12px 28px;border:0;border-radius:999px;background:#fff;color:#000;cursor:pointer}
label{margin-left:16px;color:#aaa}select{font:inherit;color:#fff;background:#222;border:1px solid #555;border-radius:10px;padding:8px}
select:disabled{opacity:.5}select:focus-visible,button:focus-visible{outline:3px solid #6af;outline-offset:3px}#talk{margin-top:32px}
#talk p{margin:0 0 12px;white-space:pre-wrap}#talk .you{color:#aaa}
</style><h1>Talk to Puffs</h1><p id="state" role="status">Press Start and just talk. You can interrupt.</p>
<button id="go">Start</button> <label>Voice <select id="voice">VOICES</select></label><div id="talk"></div><script nonce="NONCE">
const $=i=>document.getElementById(i),H={'X-Puffs-Live':'TOKEN'};let ctx,mic,ctl,at=0,on=false,last,queued=new Set();
const say=t=>$('state').textContent=t;
function line(w,t){if(!last||last.className!==w){last=document.createElement('p');last.className=w;$('talk').append(last)}
last.textContent+=t;last.scrollIntoView({block:'end'})}
function play(b){const s=atob(b),n=s.length>>1;if(!n)return;const buf=ctx.createBuffer(1,n,16000),d=buf.getChannelData(0);
for(let i=0;i<n;i++){let v=s.charCodeAt(2*i)|s.charCodeAt(2*i+1)<<8;d[i]=(v>32767?v-65536:v)/32768}
const o=ctx.createBufferSource();o.buffer=buf;o.connect(ctx.destination);at=Math.max(at,ctx.currentTime+.06);o.start(at);at+=buf.duration;queued.add(o);o.onended=()=>queued.delete(o)}
// you spoke: sound that arrived early and hasn't played yet is dropped (OpenAI sends no "interrupted" event)
function hush(){if(ctx&&at-ctx.currentTime>.5){for(const o of queued)o.stop();queued.clear();at=0}}
function end(t){if(!on)return;on=false;mic&&mic.getTracks().forEach(x=>x.stop());mic=null;const c=ctx;ctx=null;
setTimeout(()=>c&&c.close(),Math.max(0,(at-(c?c.currentTime:0))*1000)+100);ctl&&ctl.abort();$('voice').disabled=false;$('go').textContent='Start';say(t||'Ended.')}
async function go(){on=true;queued.clear();$('voice').disabled=true;last=null;at=0;$('talk').textContent='';$('go').textContent='Stop';say('Connecting...');
try{ctx=new AudioContext({sampleRate:16000});
mic=await navigator.mediaDevices.getUserMedia({audio:{echoCancellation:true,noiseSuppression:true,autoGainControl:true,channelCount:1}});
await ctx.audioWorklet.addModule('/mic.js');ctl=new AbortController();
const r=await fetch('/start',{method:'POST',headers:{...H,'X-Puffs-Voice':$('voice').value},signal:ctl.signal});if(!r.ok)return end(await r.text());
const node=new AudioWorkletNode(ctx,'mic');ctx.createMediaStreamSource(mic).connect(node);let live=false,q=Promise.resolve(),wait=0;
node.port.onmessage=e=>{if(!live||!on||wait>25)return;wait++;
q=q.then(()=>fetch('/hear',{method:'POST',headers:H,body:e.data})).catch(()=>{}).then(()=>wait--)};
const rd=r.body.pipeThrough(new TextDecoderStream()).getReader();let left='';
for(;;){const{value,done}=await rd.read();if(done)break;left+=value;const rows=left.split('\\n');left=rows.pop();
for(const x of rows){if(!x)continue;const m=JSON.parse(x);if(m.a&&ctx)play(m.a);if(m.w){if(m.w==='you')hush();line(m.w,m.t)}
if(m.s==='live'){live=true;say('Listening. You can interrupt any time.')}if(m.s==='looking')say('Looking that up...');
if(m.s==='ended')return end(m.d)}}end('Ended.')}
catch(e){end(e.name==='NotAllowedError'?'Your browser blocked the microphone. Allow it and press Start again.':'The connection ended.')}}
$('go').onclick=()=>on?end('Ended.'):go();
</script></html>"""


def options() -> str:
    now = puffs_live.voice()
    return "".join(f'<option value="{v}"{" selected" if v == now else ""}>{v.title()} ({how})</option>'
                   for v, how in puffs_live.VOICES.items())


def handler(make_session, token: str, port: int):
    """make_session(on_audio, on_text, on_state) -> a LiveSession. One conversation at a time."""
    now: dict = {"session": None}

    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        disable_nagle_algorithm = True
        page = PAGE

        def log_message(self, *a):
            pass

        def _reply(self, code: int, body: bytes = b"", kind: str = "text/plain; charset=utf-8", extra: dict | None = None):
            self.send_response(code)
            for k, v in {"Content-Type": kind, "Content-Length": str(len(body)), "Cache-Control": "no-store",
                         "X-Content-Type-Options": "nosniff", **(extra or {})}.items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(body)

        def _home(self) -> bool:   # another site's name pointed at this Mac gets nothing
            return self.headers.get("Host") == f"127.0.0.1:{port}"

        def do_GET(self):
            if self._home() and self.path == "/":
                nonce = secrets.token_urlsafe(16)
                csp = (f"default-src 'none'; script-src 'nonce-{nonce}' 'self'; style-src 'nonce-{nonce}'; "
                       "connect-src 'self'; frame-ancestors 'none'; base-uri 'none'")
                return self._reply(200, self.page.replace("NONCE", nonce).replace("TOKEN", token)
                                   .replace("VOICES", options()).encode(),
                                   "text/html; charset=utf-8", {"Content-Security-Policy": csp})
            if self._home() and self.path == "/mic.js":
                return self._reply(200, MIC.encode(), "text/javascript")
            self._reply(404)

        def do_POST(self):
            size = self.headers.get("Content-Length") or "0"
            if not (self._home() and secrets.compare_digest(self.headers.get("X-Puffs-Live", "").encode(), token.encode())
                    and size.isdigit() and int(size) <= 65536):
                self.close_connection = True
                return self._reply(403)
            body = self.rfile.read(int(size))
            if self.path == "/hear":
                s = now["session"]
                if s:
                    s.hear(body)
                return self._reply(204)
            if self.path == "/start":
                return self._start(body)
            self._reply(404)

        def _start(self, _offer: bytes = b""):
            out: queue.Queue = queue.Queue()
            old = now["session"]
            if old:
                old.stop()
            puffs_live.voice(self.headers.get("X-Puffs-Voice"))   # kept for next time too
            s = make_session(lambda pcm: out.put({"a": base64.b64encode(pcm).decode()}),
                             lambda who, words: out.put({"w": who, "t": words}),
                             lambda state, detail="": out.put({"s": state, "d": detail}))
            try:
                s.start()
            except puffs_live.LiveError as e:
                return self._reply(503, str(e).encode())
            except OSError:
                return self._reply(503, b"This Mac couldn't reach OpenAI.")
            now["session"] = s
            self._stream(out, s)
            if now["session"] is s:
                now["session"] = None

        def _stream(self, out, s):       # the conversation's events, until it ends or the page goes
            self.close_connection = True
            self.send_response(200)
            self.send_header("Content-Type", "application/x-ndjson")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Connection", "close")
            self.end_headers()
            try:
                while True:
                    try:
                        m = out.get(timeout=2)
                    except queue.Empty:
                        m = None      # an empty line: finds out if the page has gone
                    self.wfile.write((json.dumps(m) if m else "").encode() + b"\n")
                    if m and m.get("s") == "ended":
                        break
            except OSError:
                pass
            finally:
                s.stop()              # a closed tab ends the paid conversation
    return Handler


def serve(make_session, port: int = 0, handler=handler):
    token = secrets.token_urlsafe(24)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", port), http.server.BaseHTTPRequestHandler)
    server.daemon_threads = True
    server.RequestHandlerClass = handler(make_session, token, server.server_port)
    return server, token


def main(handler=handler, sessions=None) -> int:
    try:
        cfg = json.loads(CONFIG.read_text())
    except (OSError, ValueError):
        cfg = {}
    key = puffs_live.key()
    if not key:
        print("There's no live voice key yet. Run: companion/.venv/bin/python companion/puffs_live.py set-key")
        return 1
    ledger = puffs_live.ledger(cfg)
    import puffs_forecast
    kept: dict = {}

    def facts() -> str:   # today's forecast, once per run
        if "w" not in kept:
            try:
                raw, loc = puffs_forecast.fetch_raw()
                kept["w"] = puffs_forecast.build(raw, loc["city"], puffs_forecast.local_now(loc["timezone"]))["claude"]
            except Exception:
                return ""
        return kept["w"]
    tools = None
    if cfg.get("tools", True):   # on unless turned off, as in the bridge
        import puffs_tools
        tools = puffs_tools.Tools(puffs_live.notes_config(cfg))
        threading.Thread(target=tools.notes.warm, daemon=True).start()   # the first search is quick
    lookup = puffs_live.lookup_for({**cfg, "no_screen": True}, key, facts, tools)
    sessions = sessions or (lambda key, ledger, lookup: lambda a, t, s: puffs_live.LiveSession(
        key, ledger, lookup, a, t, s, voice=puffs_live.voice()))
    server, _ = serve(sessions(key, ledger, lookup), handler=handler)
    url = f"http://127.0.0.1:{server.server_port}/"
    print(f"Talk to Puffs at {url}\nThis month: about ${ledger.spent():.2f} of ${ledger.monthly_usd:.2f}. Press Control-C to quit.")
    webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
