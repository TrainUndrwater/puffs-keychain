"""Turn the long showcase page into a short tour plus four topic pages.

build_showcase.py builds the full page, then calls build(). guide.html becomes the tour (hero, four big
tiles, a few small touches, a dark "Under the hood" band for the curious, then Build and About). Each big
tile links to its own page: faces.html, chat.html, sonos.html and nest-cameras.html. The Sonos and Nest
pages reuse the full page's sections as they are, so their copy lives in build_showcase.py.

Visible text says "The Puck", with both capitals.
"""
import re
from pathlib import Path


def build(t, out_dir):
    OUT = Path(out_dir)
    head=t[:t.index('<body')]
    b=t[t.index('<body'):]
    hero=re.search(r'<header.*?</header>',b,re.S).group(0)
    def section(sid): return re.search(rf'<section id="{sid}".*?</section>',b,re.S).group(0)
    start,about=section('start'),section('about')
    footer=re.search(r'<footer>.*?</footer>',b,re.S).group(0)
    script=re.search(r'<script>.*?</script>',b,re.S).group(0)
    CSS='''
    .tile.tour { min-height:0; padding:40px 32px 32px; }
    .tile.tour .screen { width:min(240px, 70%); }
    .tile.tour .vis figure { width:88%; margin:0; } .tile.tour .vis figure img { width:100%; border-radius:18px; display:block; }
    .tile.tour p { font-size:19px; max-width:420px; margin:0 auto; }
    a.more { display:inline-block; margin-top:14px; font-size:17px; color:var(--blue); text-decoration:none; font-weight:500; }
    .feel { display:grid; grid-template-columns:repeat(2,1fr); gap:20px; }
    .feel .tile { min-height:0; padding:30px 22px 26px; } .feel .screen { width:min(190px, 80%); }
    .ph { aspect-ratio:1; border-radius:50%; border:2px dashed #b9b9bf; display:flex; align-items:center; justify-content:center; text-align:center;
          color:#86868b; font-size:14px; line-height:1.35; padding:18%; box-sizing:border-box; background:#ececf0; }
    .ph b { display:block; color:#1d1d1f; font-size:16px; margin-bottom:4px; }
    .nerd { background:#0b0b0c; color:#f5f5f7; } .nerd .eyebrow { color:#ff9f0a; } .nerd .lede { color:#a1a1a6; }
    .nerd .grid.nums .tile { background:#1c1c1e; } .nerd .tile p { color:#a1a1a6; } .nerd .tile p b, .nerd .big b { color:#f5f5f7; } .nerd .big span { color:#a1a1a6; }
    .nerd .links2 { display:flex; flex-wrap:wrap; gap:10px; margin-top:26px; }
    .nerd .links2 a { color:#f5f5f7; background:#1c1c1e; border-radius:999px; padding:10px 18px; text-decoration:none; font-size:15px; }
    .nerd .setup-note { color:#86868b; }
    .crumb { font-size:15px; margin:0 0 18px; } .crumb a { color:var(--blue); text-decoration:none; }
    .duo2 { display:grid; grid-template-columns:1fr 1fr; gap:20px; }
    .facerow { display:grid; grid-template-columns:repeat(4,1fr); gap:20px; }
    .facerow .tile { min-height:0; padding:28px 18px 24px; } .facerow .screen { width:min(180px, 90%); }
    .next { display:flex; gap:10px; flex-wrap:wrap; } .next a { background:var(--soft); color:var(--ink); border-radius:999px; padding:10px 18px; text-decoration:none; font-size:15px; }
    @media (max-width: 900px) { .feel { grid-template-columns:1fr; } .duo2 { grid-template-columns:1fr; } .facerow { grid-template-columns:1fr 1fr; }
      .feel .tile { flex-direction:row; text-align:left; gap:18px; align-items:center; padding:20px; } .feel .tile .vis { flex:0 0 38%; margin:0; } .feel .screen, .feel .ph { width:100%; } }
    '''
    head=head.replace('</style>',CSS+'</style>',1)
    def mo(name, poster, alt):
        return (f'<div class="screen"><video class="mo" muted loop playsinline preload="none" poster="guide-images/shots/{poster}.webp" aria-label="{alt}">'
                f'<source src="guide-images/motion/{name}.mp4" type="video/mp4"></video></div>')
    def img(p, alt): return f'<div class="screen"><img src="guide-images/shots/{p}.webp" alt="{alt}" loading="lazy" decoding="async"></div>'
    def tile(vis, text, cls=""): return f'<div class="tile {cls}"><div class="vis">{vis}</div><p>{text}</p></div>'
    def tour(vis, title, line, href): return f'<div class="tile tour"><div class="vis">{vis}</div><p><b>{title}</b> {line}</p><a class="more" href="{href}">See how it works ›</a></div>'
    GH="https://github.com/TrainUndrwater/puffs-keychain"
    def nav(prefix=""):
        return (f'<nav><div class="w"><b>The Puck</b><div class="links"><a href="{prefix}faces.html">Faces and drawings</a><a href="{prefix}chat.html">Chat</a>'
                f'<a href="{prefix}sonos.html">Sonos</a><a href="{prefix}nest-cameras.html">Nest cameras</a><a href="guide.html#nerd">Under the hood</a></div>'
                f'<a class="gh" href="{GH}">GitHub</a></div></nav>')
    def page(title, body, file):
        h=re.sub(r'<title>[^<]*</title>',f'<title>{title}</title>',head)
        out=h+'<body>\n'+nav()+'\n'+body+'\n'+footer+'\n'+script+'\n</body>\n</html>\n'
        out=out.replace('When a Google Nest camera sees something, the puck wakes and plays a short clip with one line on what happened.','When a camera sees something, The Puck wakes up and plays the clip, with one line on what happened.')
        out=re.sub(r'(?<![-#/\w])[Tt]he puck(?![-\w])','The Puck',out)
        (OUT/file).write_text(out)
    def next_links(skip):
        items=[('faces.html','Faces and drawings'),('chat.html','Chat'),('sonos.html','Sonos'),('nest-cameras.html','Nest cameras')]
        return '<div class="next">'+''.join(f'<a href="{h}">{n} ›</a>' for h,n in items if h!=skip)+'<a href="guide.html">The puck ›</a></div>'
    def child(sid, crumb_title, eyebrow, h2, lede, inner, note=""):
        return (f'<section id="{sid}"><div class="w">\n  <p class="crumb"><a href="guide.html">‹ The puck</a></p>\n'
                f'  <p class="eyebrow">{eyebrow}</p>\n  <h2>{h2}</h2>\n  <p class="lede">{lede}</p>\n  {inner}\n'
                + (f'  <p class="setup-note">{note}</p>\n' if note else '') + '</div></section>')

    # ---------- tour (guide.html)
    cards=''.join([
     tour(mo('face-pip','face-pip','Pip the penguin in front of the clock'),'Faces and drawings.','A little character lives in front of the clock. Ask for a drawing and it can live there too.','faces.html'),
     tour(img('real-messages','Messages: a question and its answer'),'Chat.','Press the button and ask. Answers, notes, email drafts and lists land in Messages.','chat.html'),
     tour('<figure><img src="guide-images/renders/sonos.webp" alt="The puck playing music" loading="lazy"></figure>','Sonos.','Every Sonos speaker in the house, from one little puck.','sonos.html'),
     tour(img('cam-wake','A Nest camera alert, full screen'),'Nest cameras.','When a camera sees something, The Puck wakes up and plays the clip.','nest-cameras.html'),
    ])
    feel=''.join([
     tile(img('real-now','Now: weather and the music playing'),'<b>Pull down for Now.</b> Your next event with a map and the drive time, the weather and your music. Tap any of them to open it.'),
     tile(img('real-sleep','The rest screen: only the time, in grey'),'<b>Rests like a watch.</b> Put it down and only the time is left, in dim grey. Pick it up and it’s back.'),
     tile(img('real-drawing','A drawing of a fox, full screen'),'<b>Ask it to draw.</b> “Draw a happy fox in a meadow.” A minute later it’s on the screen, and some drawings move.'),
     tile(img('real-gallery','The Gallery: drawings in a grid'),'<b>Every drawing, kept.</b> They all wait in Gallery. Push firmly on home to make one your home screen.'),
    ])
    nerd_nums=''.join([
     tile('<div class="big"><b>$85</b><span>three parts</span></div>','<b>Off the shelf.</b> A Waveshare round AMOLED board, a battery and a microSD card. No custom boards, no 3D printer.'),
     tile('<div class="big"><b>466²</b><span>1.75″ AMOLED</span></div>','<b>ESP32-S3.</b> Two 240 MHz cores, Wi-Fi and 8 MB of memory, drawing a live character over the clock.'),
     tile('<div class="big"><b>MIT</b><span>open source</span></div>','<b>All of it.</b> Firmware, the Mac bridge, the tests and the bug-finding harness. Claude Code wrote most of it.'),
    ])
    tour_body=f'''{hero}

    <section id="software"><div class="w">
      <p class="eyebrow">What it does</p>
      <h2>It draws. It remembers.<br>Sometimes it’s a bunny.</h2>
      <p class="lede">Ask about your day, keep a list, or ask for a picture. It answers out loud and remembers what you tell it.</p>
      <div class="grid four">{cards}</div>
    </div></section>

    <section id="feel"><div class="w">
      <p class="eyebrow">How it feels</p>
      <h2>Small things,<br>done nicely.</h2>
      <div class="feel">{feel}</div>
    </div></section>

    <section id="nerd" class="nerd"><div class="w">
      <p class="eyebrow">Under the hood</p>
      <h2>For the curious.</h2>
      <p class="lede">The puck runs on Anthropic or OpenAI, your pick, with one switch on your Mac.</p>
      <div class="grid two pics"><figure class="shot"><img src="guide-images/renders/size-top.webp" alt="The puck next to a quarter and an AirPods case" loading="lazy"></figure><figure class="shot"><img src="guide-images/renders/back.webp" alt="The back of the puck: battery, speaker, buzz motor and wires" loading="lazy"></figure></div>
      <div class="grid nums" style="margin-top:20px">{nerd_nums}</div>
      <p class="setup-note">With Mac + Anthropic, your voice becomes text on your Mac. With OpenAI, call audio goes straight to OpenAI.</p>
      <div class="links2"><a href="{GH}#the-device">Parts and specs ›</a><a href="{GH}#how-the-puck-thinks">How it thinks ›</a><a href="GUIDE.md">The full manual ›</a><a href="{GH}">Source on GitHub ›</a></div>
    </div></section>

    {start}

    {about}'''
    page('Meet The Puck', tour_body, 'guide.html')

    # ---------- faces.html
    faces=''.join(f'<div class="tile"><div class="vis">{mo("face-"+k,"face-"+k,n)}</div><p><b>{n}</b></p></div>'
      for k,n in (('pip','Pip the penguin'),('bramble','Bramble the owl'),('marky','Marky Skateboard'),('ollie','Ollie the otter')))
    fb = child('faces','','Faces','Pick who lives<br>in front of the clock.',
      'Each face is a little character that moves on home, standing in front of the time. Push firmly on home and swipe to pick one: every card is a live preview.',
      f'<div class="facerow">{faces}</div><div class="feel" style="margin-top:20px">'+tile(img('real-switcher','The face switcher, with Bramble the owl in the middle'),'<b>Push to switch.</b> Press firmly on home, then swipe through the faces. Tap Gallery to make a drawing your home screen.')+'</div>', f'Face files aren’t in the GitHub repository. To make your own, follow <a href="BUILDING.md">BUILDING.md</a>.')
    db = f'''<section id="drawings"><div class="w">
      <p class="eyebrow">Drawings</p>
      <h2>Ask for a picture.<br>Then change it by talking.</h2>
      <p class="lede">Say “draw a fox in a scarf” and the puck makes it. Some drawings move.</p>
      <div class="grid">
        {tile(img("real-drawing-chat","A drawing in Messages") if (OUT/"guide-images/shots/real-drawing-chat.webp").exists() else '<div class="big"><b>~20 s</b><span>for a still drawing</span></div>',"<b>It waits in Messages.</b> A card holds your request with a progress bar until the drawing is ready. Then it fills the screen once.")}
        {tile(img("real-gallery","The Gallery: drawings in a grid"),"<b>Saved in Gallery.</b> Every drawing stays in the chat and in Gallery. Moving drawings play. Push one firmly to delete it.")}
        {tile(img("real-drawing","A drawing of a fox, full screen"),"<b>Change it by voice.</b> Open a drawing and press the top button: “give the fox a hat.” Or email it to yourself.")}
      </div>
      <p class="setup-note">Drawings are made by OpenAI’s image model. Any drawing can also be home: push firmly on home and switch to Gallery.</p>
      {next_links("faces.html")}
    </div></section>'''
    page('Faces and drawings · The Puck', fb+'\n'+db, 'faces.html')

    # ---------- talk.html
    talk_tiles=''.join([
     tile(mo('just-ask','v2-listening','Pip the penguin listening'),'<b>Just ask.</b> Press the top button or tap the mic, and it answers out loud. With OpenAI, keep talking back and forth like a call.'),
     tile(img('real-messages','Messages: a question and its answer'),'<b>Answers in Messages.</b> Research, summaries and plans come back in one chat. Scroll up to read it all.'),
     tile(mo('memory','memory','A chat where the puck is told to remember something'),'<b>Learns as you use it.</b> Tell it once and it remembers.'),
     tile(img('notes','Voice notes: a list of saved notes'),'<b>Takes notes.</b> Record a thought or a whole meeting. Your Mac writes up a title, a summary and the to-dos.'),
     tile(img('draft','An email draft'),'<b>Writes your emails.</b> In your style, saved as a draft. Edit it by voice, then send it yourself.'),
     tile(img('real-now','Now: weather and the music playing'),'<b>Pull down for Now.</b> Your next event with a map and the drive time, or a fresh alert. The weather with today’s high and low, and your music with a play button. Tap any of them to open it. Scroll up for brightness.'),
     tile(img('real-calendar','Now: a made-up museum visit with a map and a 22 minute drive'),'<b>Where you’re headed.</b> Your next event comes with a map, the drive time and when to leave.'),
     tile(img('apps','The app drawer'),'<b>Everything, one swipe up.</b> Swipe up on home for every app. Hold an icon to move it.'),
     tile(img('v2-alerts','Alerts'),'<b>Alerts, when you want them.</b> To-dos and what you asked it to watch for, in their own app. Clear them with a swipe.'),
     tile('<div class="big"><b>Silent</b><span>one switch</span></div>','<b>Quiet when you need it.</b> No chimes, no spoken replies. Answers come as text, with a soft buzz.'),
    ])
    tb = child('talk','','Chat','Press the button.<br>Say what you want.',
      'Ask a question, hand off an email, keep a list or record a meeting. Everything comes back in one chat.',
      f'<div class="grid">{talk_tiles}</div>',
      'Notes: the recording becomes text on your Mac, and only that text goes to Anthropic (Claude) to write it up. Ask about a note while OpenAI is on, and that note’s text goes to OpenAI.')
    page('Chat · The Puck', tb.replace('</div></section>', next_links('chat.html')+'\n</div></section>'), 'chat.html')

    # ---------- music.html / cameras.html from existing sections
    def reuse(sid, file, title, eyebrow, extra=''):
        s=section(sid)
        if extra:
            s=s.replace('</div></section>', extra+'\n</div></section>')
        s=s.replace('<div class="w">','<div class="w">\n  <p class="crumb"><a href="guide.html">‹ The puck</a></p>',1)
        s=s.replace('</div></section>', next_links(file)+'\n</div></section>')
        page(title, s, file)
    reuse('music','sonos.html','Sonos · The Puck','Sonos',
          '<div class="feel" style="margin-top:20px">'+tile(img('real-speakers','Six rooms as tiles, each filled to its volume with the percent'),
          '<b>Every room at a glance.</b> Each room is a tile that fills with its volume. Tap one to join or leave the group.')+'</div>')
    reuse('cameras','nest-cameras.html','Nest cameras · The Puck','Nest cameras')

