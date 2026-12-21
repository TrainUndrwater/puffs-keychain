"""No live API calls: test OpenAI bridge speech, accounting, and scope."""
import tempfile
import time
import unittest
from pathlib import Path
from unittest.mock import patch
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import puffs_bridge as b
import puffs_budget as budget
import puffs_openai_brain as oa

class OpenAIBrain(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory(); self.root=Path(self.tmp.name)
        self.cfg={**b.BRIDGE_DEFAULTS,'brain':'openai','vault':str(self.root),'folder':''}
        self.b=b.Brain(self.cfg,lambda:'Today is Sunday.')
        self.b.openai_budget=budget.Daily(path=self.root/'budget.json',monthly_usd=5)
    def tearDown(self):self.tmp.cleanup()
    def test_stream_frames_and_memory(self):
        with patch.object(oa,'stream',side_effect=lambda *a,**kw:iter(['Here is your first sentence. ','Then a second sentence.'])) as call:
            parts=list(self.b.ask_stream('hello'))
            self.assertEqual(parts[0][0],'result');self.assertEqual([v for k,v in parts if k=='say'],['Here is your first sentence.','Then a second sentence.'])
            self.b.note_exchange('local question','local answer')
            list(self.b.ask_stream('and now?'));self.assertEqual(call.call_args.args[2][-1],('local question','local answer'))
            self.b.last=time.time()-16*60
            list(self.b.ask_stream('new conversation'));self.assertEqual(call.call_args.args[2],[])
    def test_puffs_context_opt_in(self):
        (self.root/'About me.md').write_text('I like walnut furniture.')
        data=oa.request_for(self.cfg,'furniture',[],b.VOICE_STYLE)
        self.assertNotIn('walnut',str(data)); self.cfg['openai_personal_context']=True
        data=oa.request_for(self.cfg,'furniture',[],b.VOICE_STYLE)
        self.assertIn('walnut',str(data));self.assertFalse(data['store']);self.assertTrue(data['stream']);self.assertNotIn('max_output_tokens',data)
    def test_no_silent_fallback(self):
        with patch.object(oa,'stream',side_effect=RuntimeError('bad request')),patch.object(self.b,'_api_stream') as claude:
            parts=list(self.b.ask_stream('hello'))
        claude.assert_not_called();self.assertIn('OpenAI',parts[-1][1]);self.assertEqual(self.b.openai_history,[])
    def test_budget_reservation_and_actual_charge(self):
        def fake(body,key,on_usage,timeout):
            self.assertGreater(self.b.openai_budget.spent(),0)
            on_usage({'input_tokens':1000,'output_tokens':100})
            yield 'Hello.'
        with patch.object(oa.puffs_chatgpt_auth,'access_token',return_value='fake'),patch.object(oa.puffs_openai,'stream_response',side_effect=fake):
            self.assertEqual(list(oa.stream(self.cfg,'hello',[],b.VOICE_STYLE,budget=self.b.openai_budget)),['Hello.'])
        self.assertAlmostEqual(self.b.openai_budget.spent(),.0035,places=4)
    def test_budget_refuses_before_request(self):
        self.b.openai_budget.spend(4.999)
        with patch.object(oa.puffs_chatgpt_auth,'access_token',return_value='fake'),patch.object(oa.puffs_openai,'stream_response') as send:
            with self.assertRaises(RuntimeError):list(oa.stream(self.cfg,'hello',[],b.VOICE_STYLE,budget=self.b.openai_budget))
            send.assert_not_called()
    def test_401_forgets_token_without_retry(self):
        import urllib.error
        err=urllib.error.HTTPError('https://api.openai.com/v1/responses',401,'Unauthorized',None,None)
        with patch.object(oa.puffs_chatgpt_auth,'access_token',return_value='fake'), \
             patch.object(oa.puffs_chatgpt_auth,'forget') as forget, \
             patch.object(oa.puffs_openai,'stream_response',side_effect=err) as send:
            with self.assertRaises(urllib.error.HTTPError):
                list(oa.stream(self.cfg,'hello',[],b.VOICE_STYLE,budget=self.b.openai_budget))
            forget.assert_called_once_with();send.assert_called_once()
    def test_separate_ledgers(self):
        self.b.budget=budget.Daily(path=self.root/'claude.json',monthly_usd=10)
        self.b.openai_budget=budget.Daily(path=self.root/'openai.json',monthly_usd=10)
        self.b.budget.spend(10)
        self.assertIs(self.b.ask_budget(),self.b.openai_budget)
        self.assertTrue(self.b.ask_budget().take('asks'))
        self.b.openai_budget.spend(1.25)
        self.cfg['brain']='api'
        self.assertIs(self.b.ask_budget(),self.b.budget)
        self.assertFalse(self.b.ask_budget().take('asks'))
        self.assertEqual(self.b.openai_budget.spent(),1.25)
        self.assertEqual(self.b.budget.spent(),10)
    def test_user_archive_provider_label(self):
        b.log_exchange(self.cfg,'hello','world'); path=next(p for p in (self.root/'Conversations').glob('20*.md'))
        self.assertIn('**OpenAI:** world',path.read_text())

if __name__=='__main__':unittest.main()
