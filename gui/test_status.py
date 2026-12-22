import unittest
from types import SimpleNamespace as D
from observe import Witness, steps
from lighting_gui import match_port,serial_key
class Extra(unittest.TestCase):
    def test_old(self):
        b=Witness()
        b.start(7)
        b.feed('[B] id=7 ADC=1753 T=1753 groups=2')
        self.assertEqual(b.light,'ON')
        self.assertIsNone(b.dropped)
        b.start(8)
        b.feed('[B] id=7 ADC=2700 T=1753 groups=3')
        self.assertIsNone(b.adc)
    def test_scenario(self):
        b=Witness()
        b.start(45)
        b.feed('[BSTAT] DEMO 45 2 2 1 2650 1753')
        self.assertEqual((b.light,b.verifies,b.dropped),('ON',2,2))
        self.assertEqual(steps('RESULT_TIMEOUT','1',[]),['done']*4+['fail'])
        b.feed('[B] START GPIO4 ADC1_CH3')
        self.assertIsNone(b.adc)
    def test_adc(self):
        b=Witness()
        b.start(85)
        b.feed('[BSTAT] LIVE 85 1 0 1 -1 1753')
        self.assertEqual(b.light,'UNKNOWN')
        self.assertEqual(steps('SENSOR_ERROR','1',[]),['done']*5)
    def test_id(self):
        p=D(vid=1,pid=2,serial_number='abc',device='COM4')
        q=D(vid=1,pid=2,serial_number='xyz',device='COM7')
        self.assertIsNone(match_port([q],serial_key(p)))
        self.assertIsNone(match_port([p,p],serial_key(p)))
        self.assertEqual(match_port([p,q],serial_key(p)),'COM4')
        self.assertIsNone(match_port([p,q],None))
    def test_milestones(self):
        for count,phase in enumerate(('READY_TIMEOUT','FRESH_TIMEOUT','DONE_TIMEOUT','RESULT_TIMEOUT'),1):
            self.assertEqual(steps(phase,'1' if count>2 else '0',[]).index('fail'),count)
