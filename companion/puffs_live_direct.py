"""Talk to Puffs with the sound going straight to OpenAI, from a page in this Mac's browser.

    companion/.venv/bin/python companion/puffs_live_direct.py

The keychain will work the same way (owner, 21 Dec 2026, 10:12 AM): the browser stands in for it here.
This program starts the call and joins it for lookups and the limit; the sound never passes through it,
and the key never reaches the page. puffs_live_mac.py is the older version, with the sound through the Mac.
"""
from __future__ import annotations

import json
import queue
import secrets
import sys
import webbrowser
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import puffs_live  # noqa: E402
import puffs_live_mac as mac  # noqa: E402

# the same page, with its sound part replaced
_top, _rest = mac.PAGE.split("<script nonce=\"NONCE\">")
PAGE = _top.replace("Talk to Puffs", "Talk to Puffs (direct)") + """<script nonce="NONCE">
const $=i=>document.getElementById(i),H={'X-Puffs-Live':'TOKEN'};let pc,mic,ctl,out,on=false,last;
const say=t=>$('state').textContent=t;
function line(w,t){if(!last||last.className!==w){last=document.createElement('p');last.className=w;$('talk').append(last)}
last.textContent+=t;last.scrollIntoView({block:'end'})}
function end(t){if(!on)return;on=false;mic&&mic.getTracks().forEach(x=>x.stop());pc&&pc.close();ctl&&ctl.abort();mic=pc=ctl=null;
if(out)out.srcObject=null;$('voice').disabled=false;$('go').textContent='Start';say(t||'Ended.')}
async function go(){on=true;last=null;$('voice').disabled=true;$('talk').textContent='';$('go').textContent='Stop';say('Connecting...');
try{const m=await navigator.mediaDevices.getUserMedia({audio:{echoCancellation:true,noiseSuppression:true,autoGainControl:true,channelCount:1}});
if(!on)return m.getTracks().forEach(x=>x.stop());mic=m;
const p=pc=new RTCPeerConnection();out=out||new Audio();out.autoplay=true;p.ontrack=e=>{out.srcObject=e.streams[0]||new MediaStream([e.track])};
p.onconnectionstatechange=()=>{if(p===pc&&p.connectionState==='failed')end('The connection to OpenAI dropped.')};
p.addTrack(mic.getAudioTracks()[0],mic);p.createDataChannel('oai-events');await p.setLocalDescription(await p.createOffer());
await new Promise(ok=>{const f=()=>p.iceGatheringState==='complete'&&ok();p.onicegatheringstatechange=f;setTimeout(ok,3000);f()});
if(!on)return;ctl=new AbortController();
const r=await fetch('/start',{method:'POST',headers:{...H,'X-Puffs-Voice':$('voice').value},body:p.localDescription.sdp,signal:ctl.signal});
if(!r.ok)return end(await r.text());
const rd=r.body.pipeThrough(new TextDecoderStream()).getReader();let left='';
for(;;){const{value,done}=await rd.read();if(done)break;left+=value;const rows=left.split('\\n');left=rows.pop();
for(const x of rows){if(!x)continue;const m=JSON.parse(x);if(m.sdp)await p.setRemoteDescription({type:'answer',sdp:m.sdp});
if(m.w)line(m.w,m.t);if(m.s==='live')say('Listening. You can interrupt any time.');if(m.s==='looking')say('Looking that up...');
if(m.s==='ended')return end(m.d)}}end('Ended.')}
catch(e){end(e.name==='NotAllowedError'?'Your browser blocked the microphone. Allow it and press Start again.':'The connection ended.')}}
$('go').onclick=()=>on?end('Ended.'):go();
</script></html>"""


def handler(make_session, token: str, port: int):
    """make_session(on_text, on_state) -> a puffs_live.DirectSession."""
    Page = mac.handler(None, token, port)
    now: dict = {"session": None}

    class Direct(Page):
        page = PAGE

        def _start(self, offer: bytes):
            out: queue.Queue = queue.Queue()
            if now["session"]:
                now["session"].stop()
            puffs_live.voice(self.headers.get("X-Puffs-Voice"))
            s = make_session(lambda who, words: out.put({"w": who, "t": words}),
                             lambda state, detail="": out.put({"s": state, "d": detail}))
            now["session"] = s
            try:
                out.put({"sdp": s.start(offer.decode("utf-8", "replace"))})
            except puffs_live.LiveError as e:
                return self._reply(503, str(e).encode())
            self._stream(out, s)
            if now["session"] is s:
                now["session"] = None
    return Direct


def main() -> int:
    return mac.main(handler, lambda key, ledger, lookup: lambda t, s: puffs_live.DirectSession(
        key, ledger, lookup, t, s, voice=puffs_live.voice()))


if __name__ == "__main__":
    raise SystemExit(main())
