"""Offline checks of Puffs's OAuth registration, callback, and credential validation."""
import contextlib
import json
import hashlib
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import textwrap
import threading
import time
import unittest
import urllib.parse
from pathlib import Path
from unittest.mock import patch
HERE=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(HERE))
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import padding, rsa
import puffs_chatgpt_auth as a
import puffs_helpers
import puffs_launch
import puffs_secrets
puffs_launch.LOG_FILE=Path(tempfile.gettempdir())/'puffs-launch-test.log'   # never the live bridge log
MAC=sys.platform=='darwin' and Path(puffs_helpers.SANDBOX_EXEC).is_file()

class Auth(unittest.TestCase):
    def test_registration_and_pkce(self):
        url=a.authorize_url('http://127.0.0.1:1234/auth/callback','urn:uuid:host','state','nonce','verifier')
        q=urllib.parse.parse_qs(urllib.parse.urlsplit(url).query)
        self.assertEqual(q['client_id'],['dynamic_agent_client']); self.assertEqual(q['agent_name_hint'],['Puffs'])
        self.assertEqual(q['code_challenge'],[a.b64url(hashlib.sha256(b'verifier').digest())]); self.assertEqual(set(q['scope'][0].split()),a.SCOPES)
        q=urllib.parse.parse_qs(urllib.parse.urlsplit(a.authorize_url('http://127.0.0.1:4321/auth/callback','host','s','n','v',{'client_id':'oaiapp_puffs'})).query)
        self.assertEqual(q['client_id'],['oaiapp_puffs']);self.assertNotIn('agent_name_hint',q)
    def test_callback_validation(self):
        self.assertEqual(a.callback_result('state=s&code=c&client_id=oaiapp_puffs','s'),('oaiapp_puffs','c'))
        self.assertEqual(a.callback_result('state=s&code=c','s',{'client_id':'oaiapp_puffs'}),('oaiapp_puffs','c'))
        for q in ['state=bad&code=c&client_id=cid','state=s&error=access_denied','state=s&code=c','state=s&code=c&client_id=dynamic_agent_client','state=s&state=s&code=c&client_id=cid']:
            with self.assertRaises(ValueError):a.callback_result(q,'s')
        with self.assertRaises(ValueError):a.callback_result('state=s&code=c&client_id=wrong','s',{'client_id':'oaiapp_puffs'})
    def test_signed_identity(self):
        private=rsa.generate_private_key(public_exponent=65537,key_size=2048); pub=private.public_key().public_numbers()
        enc=lambda n:a.b64url(n.to_bytes((n.bit_length()+7)//8,'big'))
        jwks={'keys':[{'kid':'key','kty':'RSA','n':enc(pub.n),'e':enc(pub.e)}]}
        base={'iss':a.ISSUER,'aud':'cid','exp':200,'iat':50,'sub':'owner','nonce':'n'}
        def token(claims):
            parts='.'.join(a.b64url(json.dumps(x).encode()) for x in [{'alg':'RS256','kid':'key'},claims]);return parts+'.'+a.b64url(private.sign(parts.encode(),padding.PKCS1v15(),hashes.SHA256()))
        self.assertEqual(a.validate_id_token(token(base),'cid','n',jwks,now=100)['sub'],'owner')
        for override in [{'iss':'another issuer'},{'aud':'other'},{'exp':99},{'nonce':'bad'},{'sub':'another'}]:
            with self.assertRaises(ValueError):a.validate_id_token(token({**base,**override}),'cid','n',jwks,now=100,subject='owner')
        from cryptography.exceptions import InvalidSignature
        def headed(header):
            parts='.'.join(a.b64url(json.dumps(x).encode()) for x in [header,base]);return parts+'.'+a.b64url(private.sign(parts.encode(),padding.PKCS1v15(),hashes.SHA256()))
        for header in ({'alg':'none','kid':'key'},{'alg':'HS256','kid':'key'},{'alg':'RS256','kid':'other'},{'alg':'RS256'}):
            with self.assertRaises(ValueError):a.validate_id_token(headed(header),'cid','n',jwks,now=100)
        for override in ({'iat':1000},{'sub':''}):
            with self.assertRaises(ValueError):a.validate_id_token(token({**base,**override}),'cid','n',jwks,now=100)
        value=token(base); parts=value.split('.');raw=bytearray(a.unb64(parts[2]));raw[0]^=1;parts[2]=a.b64url(raw)
        with self.assertRaises(InvalidSignature):a.validate_id_token('.'.join(parts),'cid','n',jwks,now=100)
    def test_scope_and_refresh(self):
        tokens={'scope':' '.join(a.SCOPES),'token_type':'Bearer','expires_in':3600,'access_token':'a','refresh_token':'r'}
        old=a.record(tokens,'cid','host',{'sub':'owner'},now=0)
        with self.assertRaises(ValueError):a.record({**tokens,'scope':'openid'},'cid','host',{'sub':'owner'})
        updated={**tokens,'access_token':'new','refresh_token':'rotated'}
        with patch.object(a,'locked',side_effect=contextlib.nullcontext),patch.object(a,'load',return_value=old),patch.object(a,'http_json',return_value=updated) as req,patch.object(a,'save') as save:
            self.assertEqual(a.renew()['access_token'],'new');self.assertEqual(req.call_args.args[1]['client_id'],'cid');self.assertEqual(save.call_args.args[0]['refresh_token'],'rotated')
        with patch.object(a,'load',return_value=old),patch.object(a,'http_json') as req:
            self.assertTrue(a.configured());req.assert_not_called()
    def test_endpoint_allowlist(self):
        previous={'client_id':'oaiapp_puffs','id_token':'SECRET','access_token':'SECRET','refresh_token':'SECRET'}
        self.assertNotIn('SECRET',a.authorize_url('http://127.0.0.1:1/auth/callback','h','s','n','v',previous))
        for url in ['http://auth.openai.com/a','https://auth.openai.com.evil/a','https://auth.openai.com@evil/a']:
            with self.assertRaises(ValueError):a.endpoint_url(url)


class Renewal(unittest.TestCase):
    """Each renewal replaces the refresh token, so using one twice or losing one ends the sign-in."""

    def setUp(self):
        tmp=tempfile.TemporaryDirectory();self.addCleanup(tmp.cleanup)
        self.store,self.used,self.good,self.refuse={},[],'refresh-0',0
        def put(name,text):
            if self.refuse:
                self.refuse-=1;raise puffs_secrets.SecretError('refused')
            self.store[name]=text
        def openai(url,form=None):
            self.used.append(form['refresh_token'])
            if form['refresh_token']!=self.good:raise OSError('refresh_token_reused')
            n=len(self.used);self.good=f'refresh-{n}';time.sleep(0.02)
            return {'access_token':f'access-{n}','refresh_token':self.good,'token_type':'Bearer','expires_in':3600,'id_token':None}
        for p in (patch.object(puffs_secrets,'get',side_effect=lambda n:self.store.get(n)),patch.object(puffs_secrets,'put',side_effect=put),
                  patch.object(a,'http_json',side_effect=openai),patch.object(a,'LOCK',Path(tmp.name)/'puffs'/'lock'),
                  patch.object(puffs_helpers,'link',return_value=None),patch.object(a.time,'sleep',side_effect=lambda s:None)):
            p.start();self.addCleanup(p.stop)
        self.store[a.KEYCHAIN_ITEM]=json.dumps({'client_id':'cid','host':'h','subject':'owner','scopes':sorted(a.SCOPES),'refresh_token':'refresh-0'})
        a.forget();self.addCleanup(a.forget)

    def test_one_token_is_kept_for_its_hour(self):
        self.assertEqual([a.access_token() for _ in range(3)],['access-1']*3);self.assertEqual(self.used,['refresh-0'])
        a._held['expires_at']=time.time()+60   # under two minutes left
        self.assertEqual(a.access_token(),'access-2');self.assertEqual(self.used,['refresh-0','refresh-1'])
        a.forget();self.assertEqual(a.access_token(),'access-3')

    def test_asks_at_once_renew_once_and_two_programs_take_turns(self):
        got=[];ts=[threading.Thread(target=lambda:got.append(a.access_token())) for _ in range(5)]
        [t.start() for t in ts];[t.join() for t in ts]
        self.assertEqual((got,self.used),(['access-1']*5,['refresh-0']))
        got=[];ts=[threading.Thread(target=lambda:got.append(a.renew()['access_token'])) for _ in range(4)]
        [t.start() for t in ts];[t.join() for t in ts]
        self.assertEqual(sorted(got),['access-2','access-3','access-4','access-5'])
        self.assertEqual(len(set(self.used)),5)   # never the same refresh token twice

    def test_only_the_lasting_part_is_stored_and_it_fits(self):
        a.renew();kept=json.loads(self.store[a.KEYCHAIN_ITEM])
        self.assertEqual(kept['refresh_token'],'refresh-1');self.assertNotIn('access_token',kept);self.assertNotIn('id_token',kept)
        # `security -i` cuts at 4096 characters and would run the rest as a command (21 Dec)
        with self.assertRaises(ValueError):a.save({'client_id':'c','refresh_token':'r'*4000})
        self.assertEqual(json.loads(self.store[a.KEYCHAIN_ITEM]),kept)
        self.assertLess(len(puffs_secrets.base64.b64encode(b'x'*a.MAX_STORED))+200,4096)

    def test_a_refused_save_is_tried_again_then_fails_closed(self):
        self.refuse=2;self.assertEqual(a.access_token(),'access-1')
        a.forget();self.refuse=9
        with self.assertRaises(puffs_secrets.SecretError):a.access_token()
        self.assertEqual(a._held,{})

    def test_not_signed_in(self):
        self.store.clear();self.assertFalse(a.configured())
        with self.assertRaises(RuntimeError):a.access_token()
        self.assertEqual(self.used,[])


# Stands in for puffs_chatgpt_auth.py token-for-bridge: the real program, with a file for the Keychain and for OpenAI
FAKE='''
import json, sys, time
from pathlib import Path
sys.path.insert(0, {here!r})
import puffs_chatgpt_auth as a, puffs_secrets
box = Path({box!r})
puffs_secrets.get = lambda n: (box / "keychain").read_text() if (box / "keychain").exists() else None
puffs_secrets.put = lambda n, t: (box / "keychain").write_text(t)
a.LOCK = box / "lock"
def openai(url, form=None):
    if (box / "slow").exists(): time.sleep(2)
    now = (box / "openai").read_text()
    if form["refresh_token"] != now: raise OSError("refresh_token_reused")
    new = "refresh-" + str(int(now.split("-")[1]) + 1)
    (box / "openai").write_text(new)
    return {{"access_token": "access-for-" + new, "refresh_token": new, "token_type": "Bearer", "expires_in": 3600}}
a.http_json = openai
sys.argv = ["x", "token-for-bridge"]
raise SystemExit(a.main())
'''


@unittest.skipUnless(MAC,'macOS sandbox')
class FromTheSandbox(unittest.TestCase):
    """The bridge's real sandbox and the real launcher: the hourly renewal works where the bridge can't write."""

    def setUp(self):
        base=Path.home()/'.cache';base.mkdir(exist_ok=True)
        self.box=Path(tempfile.mkdtemp(prefix='puffs-auth-test-',dir=base));self.addCleanup(shutil.rmtree,self.box,True)
        (self.box/'openai').write_text('refresh-0')
        (self.box/'keychain').write_text(json.dumps({'client_id':'cid','host':'h','subject':'owner','scopes':sorted(a.SCOPES),'refresh_token':'refresh-0'}))
        (self.box/'fake.py').write_text(FAKE.format(here=str(HERE),box=str(self.box)))
        self.mine,self.theirs=socket.socketpair(socket.AF_UNIX,socket.SOCK_DGRAM)
        self.server=puffs_launch.Server(self.mine,{})
        self.server.TOKEN_ARGV=[sys.executable,'-I',str(self.box/'fake.py')]
        threading.Thread(target=self.server.serve,daemon=True).start()
        self.addCleanup(self.mine.close);self.addCleanup(self.theirs.close)

    def bridge(self,code):
        vault=self.box/'vault';vault.mkdir(exist_ok=True)
        cfg={'vault':str(vault),'audio_dir':str(self.box/'audio'),'model':str(self.box/'m/x.bin')}
        prefix=puffs_launch.bridge_argv(cfg,[],sys.executable)[:-2]
        code='import os,sys;sys.path.insert(0,os.getcwd());import puffs_chatgpt_auth as a\n'+textwrap.dedent(code)
        return subprocess.run(prefix+[sys.executable,'-I','-c',code],cwd=str(HERE),capture_output=True,text=True,timeout=60,
                              env={**os.environ,puffs_helpers.SPAWN_FD:str(self.theirs.fileno())},pass_fds=[self.theirs.fileno()])

    def test_renews_after_rotation_and_never_sees_the_refresh_token(self):
        r=self.bridge("""
            print(a.access_token()); print(a.access_token()); a.forget(); print(a.access_token())
            print(sorted(a._held))
            try: open(%r).read(); print('readable')
            except OSError: print('closed')
        """%str(self.box/'keychain'))
        self.assertEqual(r.stdout.split('\n')[:5],['access-for-refresh-1','access-for-refresh-1','access-for-refresh-2',"['access_token', 'expires_at']",'closed'],r.stderr)
        self.assertEqual(json.loads((self.box/'keychain').read_text())['refresh_token'],'refresh-2')

    def test_a_used_up_sign_in_fails_closed(self):
        (self.box/'openai').write_text('refresh-7')
        r=self.bridge("""
            try: print('got', a.access_token())
            except Exception as e: print(type(e).__name__, a._held)
        """)
        self.assertEqual(r.stdout.strip(),'RuntimeError {}',r.stderr)

    def test_a_slow_renewal_is_saved_and_used_by_the_next_ask(self):
        (self.box/'slow').touch()
        r=self.bridge("""
            import time; a.RENEW_WAIT=0.5
            for _ in range(2):   # gives up, then "already being renewed"
                try: print('got', a.access_token())
                except Exception as e: print('no token')
            time.sleep(4); os.environ['x']=''; a.RENEW_WAIT=20; print(a.access_token())
        """)
        self.assertEqual(r.stdout.split('\n')[:3],['no token','no token','access-for-refresh-2'],r.stderr)

    def test_the_launcher_runs_only_its_own_command(self):
        self.assertEqual(puffs_launch.Server.TOKEN_ARGV[1:],['-I',str(HERE/'puffs_chatgpt_auth.py'),'token-for-bridge'])
        r=self.bridge("""
            import puffs_helpers
            for req in ({'op':'chatgpt_token','argv':['/bin/echo','hi'],'item':'other'},{'op':'keychain','name':'google-sdm'}):
                try: print(puffs_helpers.link().ask(req))
                except OSError as e: print('refused')
        """)
        self.assertEqual(r.stdout.split(),['refused','refused'],r.stderr)


if __name__=='__main__':unittest.main()
