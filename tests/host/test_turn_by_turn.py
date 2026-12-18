import os, re, unittest
M = os.path.join(os.path.dirname(__file__), '..', '..', 'firmware', 'main')
rd = lambda f: open(os.path.join(M, f)).read()


class TurnByTurn(unittest.TestCase):
    """Owner, 17 Dec 1:58 PM: no always-on listening (it picked up its own voice). Talk-over and its echo
    canceller are behind PUFFS_TALK_OVER, default off; with it off nothing listens to the mics while an answer plays."""
    def test_default_off(self):
        k = rd('Kconfig.projbuild')
        blk = k.split('config PUFFS_TALK_OVER')[1].split('config ')[0]
        self.assertIn('default n', blk)
        self.assertNotIn('PUFFS_VOICE_AEC', k + rd('audio.c') + rd('app.h'))

    def test_canceller_and_barge_only_with_it(self):
        a = rd('audio.c')
        for anchor in ('app_post(EV_VOICE_BARGE, 0);', 'aec_frame(mono);', 'ref_push(m, k);'):
            i = a.index(anchor)
            self.assertGreater(a.rfind('#if CONFIG_PUFFS_TALK_OVER', 0, i), a.rfind('#endif', 0, i), anchor)
        self.assertEqual(a.count('app_post(EV_VOICE_BARGE'), 1)

    def test_mic_waits_for_the_voice(self):   # 2:06 PM: it heard its own reply through the new speaker
        m = rd('main.c')
        self.assertIn('audio_speaker_quiet(150) && audio_chime_done(150);', m)
        self.assertIn('bool audio_speaker_quiet(int tail_ms)', rd('audio.c'))
        # a wake word or hands-free start begins an ask only from idle; while it speaks only BOOT (arg 3) acts
        i = m.index('} else if (MILESTONE >= 5 && talk == TALK_IDLE) {')
        self.assertLess(m.index('case EV_WAKE_WORD:'), i)
        self.assertIn('if (hf && audio_voice_run_ms() >= 600', m)
        ready = m.split('bool ready = ')[1].split(';')[0]
        self.assertIn('talk == TALK_IDLE', ready)
