#!/usr/bin/env python3
"""Owner-operated Sign in with ChatGPT for the local Puffs experiment.

Public OAuth client, PKCE and loopback callback; credentials kept in the
existing Puffs macOS Keychain, never borrowed from another application.

Renewing (hourly) happens outside the bridge's sandbox: bridge.sb lets the bridge read the
Keychain but not write it, and OpenAI replaces the refresh token at every renewal, so a renewal
that can't be saved ends the sign-in. The bridge asks puffs_launch.py, which runs
`puffs_chatgpt_auth.py token-for-bridge`; the answer is an access token and its expiry on a pipe,
never the refresh token. Access tokens stay in the bridge's memory and are never stored.
"""
from __future__ import annotations
import argparse
import base64
import contextlib
import fcntl
import hashlib
import hmac
import http.server
import json
import os
from pathlib import Path
import secrets
import select
import sys
import threading
import time
import urllib.parse
import urllib.request
import uuid
import webbrowser

sys.path.insert(0,str(Path(__file__).resolve().parent))   # run as a script with python -I
import puffs_helpers
import puffs_secrets
from experimental.puffs_openai import NoRedirect

ISSUER='https://auth.openai.com'
RESOURCE='https://api.openai.com/v1'
AUTHORIZE=ISSUER+'/api/accounts/authorize'
TOKEN=ISSUER+'/api/accounts/oauth/token'
DISCOVERY=ISSUER+'/.well-known/openid-configuration'
SCOPES={'openid','profile','email','offline_access','resource.invoke','chatgpt.tokens.use.direct'}
KEYCHAIN_ITEM='chatgpt-plan-puffs'
HOST_ITEM='chatgpt-plan-host-id'
LOCK=Path('~/.config/puffs/chatgpt-plan.lock').expanduser()
LASTING=('client_id','host','subject','email','scopes','refresh_token')   # all that is stored
MAX_STORED=2900     # `security -i` cuts a line at 4096 characters and runs the rest as a new command
RENEW_WAIT=20       # seconds the bridge waits for the launcher's answer


def b64url(raw): return base64.urlsafe_b64encode(raw).decode().rstrip('=')
def unb64(value): return base64.urlsafe_b64decode(value+'='*(-len(value)%4))


def endpoint_url(url):
    parsed=urllib.parse.urlsplit(url)
    if parsed.scheme!='https' or parsed.netloc!='auth.openai.com' or parsed.username or parsed.password or parsed.fragment:
        raise ValueError('Invalid OAuth endpoint')
    return url


def http_json(url, form=None):
    req=urllib.request.Request(endpoint_url(url),data=urllib.parse.urlencode(form).encode() if form is not None else None,
        headers={'Accept':'application/json',**({'Content-Type':'application/x-www-form-urlencoded'} if form is not None else {})})
    with urllib.request.build_opener(NoRedirect()).open(req,timeout=15) as r:
        data=r.read(256_001)
    if len(data)>256_000: raise ValueError('Oversized OAuth response')
    return json.loads(data)


def validate_id_token(token,client_id,nonce,jwks,now=None,subject=None):
    # Verify RS256 using the project's already-pinned cryptography dependency.
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import padding,rsa
    encoded_header,encoded_claims,sig=token.split('.')
    header=json.loads(unb64(encoded_header)); claims=json.loads(unb64(encoded_claims))
    if header.get('alg')!='RS256' or not header.get('kid'): raise ValueError('Unexpected signing algorithm')
    keys=[k for k in jwks.get('keys',[]) if k.get('kid')==header['kid'] and k.get('kty')=='RSA' and k.get('use','sig')=='sig' and k.get('alg','RS256')=='RS256']
    if len(keys)!=1: raise ValueError('No matching signing key')
    k=keys[0]; key=rsa.RSAPublicNumbers(int.from_bytes(unb64(k['e']),'big'),int.from_bytes(unb64(k['n']),'big')).public_key()
    key.verify(unb64(sig),(encoded_header+'.'+encoded_claims).encode(),padding.PKCS1v15(),hashes.SHA256())
    current=time.time() if now is None else now
    aud=claims.get('aud'); aud=[aud] if isinstance(aud,str) else aud
    if (claims.get('iss')!=ISSUER or not isinstance(aud,list) or client_id not in aud or
        (len(aud)>1 and claims.get('azp')!=client_id) or ('azp' in claims and claims['azp']!=client_id) or
        type(claims.get('exp')) not in (int,float) or claims['exp']<=current or
        type(claims.get('iat')) not in (int,float) or claims['iat']>current+60 or
        not isinstance(claims.get('sub'),str) or not claims['sub']):
        raise ValueError('Invalid ID token claims')
    if nonce is not None and (not isinstance(claims.get('nonce'),str) or not hmac.compare_digest(claims['nonce'],nonce)):
        raise ValueError('Nonce mismatch')
    if subject is not None and claims['sub']!=subject:raise ValueError('Account mismatch')
    return claims


def authorize_url(redirect,host,state,nonce,verifier,previous=None):
    params={'client_id':previous['client_id'] if previous else 'dynamic_agent_client','ext_agent_host_id':host,'response_type':'code','redirect_uri':redirect,'scope':' '.join(sorted(SCOPES)),'resource':RESOURCE,'state':state,'nonce':nonce,'code_challenge_method':'S256','code_challenge':b64url(hashlib.sha256(verifier.encode()).digest())}
    if not previous:params['agent_name_hint']='Puffs'
    # No retained token in URLs; the account chooser plus identity validation
    # suffices for reauthorization and avoids writing token-bearing URLs to logs.
    return AUTHORIZE+'?'+urllib.parse.urlencode(params)


def callback_result(query,state,previous=None):
    fields=urllib.parse.parse_qs(query,keep_blank_values=True)
    if any(len(v)!=1 for v in fields.values()):raise ValueError('Duplicate callback field')
    value=lambda k:fields.get(k,[''])[0]
    if not hmac.compare_digest(value('state'),state):raise ValueError('State mismatch')
    if value('error'):raise ValueError('Authorization denied')
    cid=value('client_id') or (previous or {}).get('client_id','')
    if not cid or cid=='dynamic_agent_client' or (previous and cid!=previous['client_id']) or not value('code'):
        raise ValueError('Incomplete or mismatched callback')
    return cid,value('code')


def record(tokens,cid,host,claims,previous=None,now=None):
    granted=set(tokens.get('scope','').split())
    if not SCOPES.issubset(granted) or tokens.get('token_type','').lower()!='bearer':raise ValueError('ChatGPT plan scopes not granted')
    if not all(isinstance(tokens.get(k),str) and tokens[k] for k in ('access_token','refresh_token')):raise ValueError('Missing credentials')
    expiry=tokens.get('expires_in')
    if type(expiry) is not int or not 0<expiry<=86400:raise ValueError('Invalid expiration')
    return {'client_id':cid,'host':host,'subject':claims['sub'],'email':claims.get('email',''),'scopes':sorted(granted),'access_token':tokens['access_token'],'refresh_token':tokens['refresh_token'],'id_token':tokens.get('id_token') or (previous or {}).get('id_token'),'expires_at':(time.time() if now is None else now)+expiry}


def load():
    # Bypass the existing process cache: the owner can sign in or refresh from
    # another process. All refresh and write operations use the same file lock.
    puffs_secrets._cache.pop(KEYCHAIN_ITEM,None)
    raw=puffs_secrets.get(KEYCHAIN_ITEM)
    return json.loads(raw) if raw else None


@contextlib.contextmanager
def locked():
    LOCK.parent.mkdir(mode=0o700,parents=True,exist_ok=True)
    fd=os.open(LOCK,os.O_CREAT|os.O_RDWR|os.O_NOFOLLOW,0o600)
    with os.fdopen(fd,'w') as f:
        fcntl.flock(f,fcntl.LOCK_EX)
        yield


def save(value):
    """The long-lived part only. Tried again before giving up: the old refresh token is already used up."""
    text=json.dumps({k:value[k] for k in LASTING if k in value},separators=(',',':'))
    if len(text.encode())>MAX_STORED:raise ValueError('ChatGPT sign-in is too long for the Keychain')
    for attempt in range(3):
        try:return puffs_secrets.put(KEYCHAIN_ITEM,text)
        except puffs_secrets.SecretError:
            if attempt==2:raise
            time.sleep(0.5)

def host_id():
    value=puffs_secrets.get(HOST_ITEM)
    if not value:
        value='urn:uuid:'+str(uuid.uuid4());puffs_secrets.put(HOST_ITEM,value)
    return value


def jwks():
    discovery=http_json(DISCOVERY)
    if discovery.get('issuer')!=ISSUER:raise ValueError('Unexpected discovery issuer')
    return http_json(discovery['jwks_uri'])


def sign_in():
    with locked():
        previous=load(); host=host_id()
        state,nonce,verifier=(secrets.token_urlsafe(48) for _ in range(3))
        result={}
        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self,*args):pass # never record the callback URL or authorization code
            def do_GET(self):
                path=urllib.parse.urlsplit(self.path)
                if path.path!='/auth/callback' or self.headers.get('Host')!=f'127.0.0.1:{self.server.server_port}':
                    self.send_error(404);return
                try: result['callback']=callback_result(path.query,state,previous); msg=b'Puffs received the callback. Return to Terminal to finish verification.'
                except ValueError:
                    result['error']=True;msg=b'Authorization was not completed. Return to Terminal.'
                self.send_response(200);self.send_header('Content-Type','text/plain; charset=utf-8');self.send_header('Cache-Control','no-store');self.send_header('Content-Length',str(len(msg)));self.end_headers();self.wfile.write(msg)
        with http.server.HTTPServer(('127.0.0.1',0),Handler) as server:
            server.timeout=1; redirect=f'http://127.0.0.1:{server.server_port}/auth/callback'
            print('Opening the official ChatGPT authorization page. Approve Puffs in your browser.',flush=True)
            if not webbrowser.open(authorize_url(redirect,host,state,nonce,verifier,previous)):raise RuntimeError('Browser could not open')
            deadline=time.monotonic()+180
            while not result and time.monotonic()<deadline:server.handle_request()
        if 'callback' not in result:raise RuntimeError('Authorization timed out or was refused')
        cid,code=result['callback']; tokens=http_json(TOKEN,{'grant_type':'authorization_code','client_id':cid,'code':code,'code_verifier':verifier,'redirect_uri':redirect,'resource':RESOURCE})
        claims=validate_id_token(tokens['id_token'],cid,nonce,jwks(),subject=(previous or {}).get('subject'))
        save(record(tokens,cid,host,claims,previous));print('Puffs ChatGPT authorization saved in your Mac Keychain. No inference was sent.')


def renew():
    """A new access token. Only outside the bridge's sandbox: the new refresh token must be saved."""
    with locked():   # one at a time, each reading the newest refresh token
        old=load()
        if not old or not SCOPES.issubset(old.get('scopes',[])):raise RuntimeError('Puffs is not authorized with ChatGPT')
        tokens=http_json(TOKEN,{'grant_type':'refresh_token','client_id':old['client_id'],'refresh_token':old['refresh_token'],'resource':RESOURCE})
        claims={'sub':old['subject'],'email':old.get('email','')}
        if tokens.get('id_token'):
            claims=validate_id_token(tokens['id_token'],old['client_id'],None,jwks(),subject=old['subject'])
        # A refresh may omit scope when unchanged.
        tokens.setdefault('scope',' '.join(old['scopes']))
        new=record(tokens,old['client_id'],old['host'],claims,old)
        save(new)
        return {'access_token':new['access_token'],'expires_at':new['expires_at']}


def renew_through_launcher(link):
    r,w=os.pipe()
    try:
        try:link.ask({'op':'chatgpt_token'},[w])
        finally:os.close(w)
        data=b'';deadline=time.monotonic()+RENEW_WAIT
        while True:   # never stopped halfway: a late renewal still gets saved, and the next ask uses it
            left=deadline-time.monotonic()
            if left<=0 or not select.select([r],[],[],left)[0]:raise RuntimeError('ChatGPT sign-in renewal took too long')
            chunk=os.read(r,65536)
            if not chunk:break
            data+=chunk
            if len(data)>64_000:raise RuntimeError('Oversized renewal answer')
    finally:os.close(r)
    if not data:raise RuntimeError('ChatGPT sign-in was not renewed')
    return json.loads(data)


_held={}
_hold=threading.Lock()

def access_token():
    """The current access token, renewed when it has under two minutes left. Raises when it can't be."""
    with _hold:
        if _held.get('expires_at',0)>time.time()+120:return _held['access_token']
        _held.clear()
        link=puffs_helpers.link()   # set only when the bridge runs inside its sandbox
        got=renew_through_launcher(link) if link else renew()
        if not isinstance(got.get('access_token'),str) or not got['access_token'] or not isinstance(got.get('expires_at'),(int,float)):
            raise RuntimeError('ChatGPT sign-in was not renewed')
        _held.update(got);return got['access_token']


def forget():
    """After OpenAI refuses the access token (401): the next ask renews it."""
    with _hold:_held.clear()


def configured():
    try:
        value=load();return bool(value and SCOPES.issubset(value.get('scopes',[])) and value.get('refresh_token'))
    except Exception:return False


def main():
    p=argparse.ArgumentParser(description='Authorize the local Puffs ChatGPT client');p.add_argument('command',choices=['sign-in','status','token-for-bridge']);args=p.parse_args()
    try:
        if args.command=='status':print('Puffs ChatGPT authorization configured' if configured() else 'Puffs ChatGPT authorization not configured');return 0
        if args.command=='token-for-bridge':   # started by puffs_launch.py, its output is the bridge's pipe
            if sys.stdout.isatty():print('Only the Puffs launcher uses this.');return 2
            answer=json.dumps(renew());sys.stdout.write(answer);sys.stdout.flush();return 0
        sign_in();return 0
    except Exception as e:
        # HTTP errors and OAuth content may contain sensitive data. Never print them.
        if args.command=='token-for-bridge':return 1   # nothing on the pipe: the bridge's ask fails
        print('Puffs authorization not completed ('+type(e).__name__+'). No inference sent.');return 1

if __name__=='__main__':raise SystemExit(main())
