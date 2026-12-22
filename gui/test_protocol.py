"""Run with python -m unittest -v test_protocol. No boards or serial packages required."""
import csv
from pathlib import Path
import tempfile
import unittest

from protocol import Session,State,Journal,Lines,counter_path


class Check(unittest.TestCase):
    def setUp(self):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base=Path(tmp.name)
        self.out=[]
        self.j=Journal(self.base,"COMtest")
        self.addCleanup(self.j.close)
        self.s=Session(self.base/"last_id.txt",self.j)
        self.s.feed("STATE 2 6 25 OFFLINE UP UP UNKNOWN NA 0",0)
        self.s.feed("STATE 2 7 25 OFFLINE UP UP UNKNOWN NA 0",2)

    def tx(self,wire):
        self.out.append(wire)
        return len(wire)

    def go(self):
        self.assertTrue(self.s.request("ON",2.2,self.tx))
        self.assertEqual(self.out,[b"REQ 2 26 ON\n"])

    def test_split(self):
        fr=Lines()
        self.assertEqual(list(fr.feed(b'boot\nSTA')),["boot"])
        self.assertEqual(list(fr.feed(b'TE\r\nabc\n')),["STATE","abc"])
        self.assertEqual(list(fr.feed(b'x'*200+b'\nnew\n')),["new"])

    def test_disallowed(self):
        for line in ["STATE 2 8 26 OK UP UP ON 4096 1","STATE 2 8 0 OK UP UP ON 10 1",
                     "STATE 2 8 25 FAKE UP UP UNKNOWN NA 0","STATE 2 8 26 OK UP UP ON 1 0",
                     "STATE 2 8 26 SENSOR_ERROR UP UP OFF 0 1","STATE 2 8 26 IDLE UP UP UNKNOWN NA 0"]:
            self.assertIsNone(State.parse(line))

    def test_normal_csv_and_guard(self):
        self.assertFalse(self.s.ready(2))
        self.go()
        self.assertFalse(self.s.request("OFF",2.21,self.tx))
        for seq,stage in enumerate(("WAIT_READY","WAIT_FRESH","WAIT_DONE","WAIT_RESULT"),8):
            self.s.feed(f"STATE 2 {seq} 26 {stage} UP UP UNKNOWN NA {int(seq>=10)}",2.3+seq/100)
        self.s.feed("STATE 2 12 26 OK UP UP ON 2726 1",2.6)
        self.s.feed("STATE 2 13 26 OK UP UP ON 2726 1",4)
        self.assertEqual(len(self.s.history),1)
        self.assertEqual((self.s.history[0].result,self.s.history[0].ms),("OK",400))
        self.assertFalse(self.s.ready(4))
        self.assertTrue(self.s.request("OFF",4.8,self.tx))
        self.s.feed("STATE 2 14 27 OK UP UP OFF 674 1",5.3)
        with self.j.path.open(encoding="utf-8-sig") as f:
            rows=[r for r in csv.DictReader(f) if r["event"]=="RESULT"]
        self.assertEqual([(r["id"],r["target"],r["adc"]) for r in rows],[("26","ON","2726"),("27","OFF","674")])

    def test_offline_lock(self):
        self.s.feed("STATE 2 8 25 OFFLINE UP DOWN UNKNOWN NA 0",2.1)
        self.assertFalse(self.s.request("ON",2.3,self.tx))
        self.assertFalse(self.out)

    def test_wrong_id_stale_and_timeout(self):
        self.go()
        self.assertFalse(self.s.feed("STATE 2 7 26 OK UP UP ON 2200 1",2.5))
        for n in range(3,13):
            self.s.feed(f"STATE 2 {n+5} 25 OK UP UP ON 2200 1",n)
        self.s.tick(12.21)
        self.assertEqual(self.s.history[0].result,"PC_TIMEOUT")
        self.s.feed("STATE 2 18 26 OK UP UP ON 2200 1",13)
        self.assertEqual(len(self.s.history),1)
        self.assertEqual(len(self.out),1)

    def test_mismatch(self):
        self.go()
        self.s.feed("STATE 2 8 26 MISMATCH UP UP OFF 831 1",3)
        self.assertEqual(self.s.history[0].result,"MISMATCH")

    def test_result_timeout(self):
        self.go()
        self.s.feed("STATE 2 8 26 RESULT_TIMEOUT UP UP UNKNOWN NA 1",4.4)
        self.assertEqual((self.s.history[0].result,self.s.history[0].sent),("RESULT_TIMEOUT","1"))

    def test_reboot(self):
        self.go()
        self.s.feed("STATE 3 1 0 IDLE DOWN DOWN UNKNOWN NA 0",3)
        self.assertEqual(self.s.history[0].result,"C_REBOOT")
        self.assertFalse(self.s.feed("STATE 2 120 26 OK UP UP ON 2000 1",3.2))
        self.s.feed("STATE 3 2 0 IDLE UP UP UNKNOWN NA 0",5.2)
        self.assertEqual(len(self.out),1)
        self.s.request("OFF",5.4,self.tx)
        self.assertEqual(self.out[-1],b"REQ 3 27 OFF\n")

    def test_stale_heartbeat(self):
        self.go()
        self.s.feed("STATE 2 8 26 WAIT_RESULT UP UP UNKNOWN NA 1",3)
        self.s.feed("STATE 2 8 26 WAIT_RESULT UP UP UNKNOWN NA 1",5)
        self.s.tick(6)
        self.assertFalse(self.s.online)
        self.assertEqual(self.s.history[0].result,"C_LOST")
        self.s.feed("STATE 2 9 26 OK UP UP ON 2000 1",6.1)
        self.assertEqual(len(self.out),1)
        self.assertEqual(self.s.history[0].result,"C_LOST")

    def test_shared_ids(self):
        pc=self.base/"B_Sensor"/"pc"
        pc.mkdir(parents=True)
        (pc/"check_abc.py").touch()
        counter=counter_path(self.base/"Lighting_GUI")
        self.assertEqual(counter,pc/"last_id.txt")
        counter.write_text("60")
        self.s.counter=counter
        self.s.request("ON",2.2,self.tx)
        self.assertEqual(self.out,[b"REQ 2 61 ON\n"])

    def test_bad_reply(self):
        self.go()
        self.s.feed("STATE 2 8 26 OK UP UP OFF 674 1",3)
        self.assertEqual(self.s.history[0].result,"INCONSISTENT")


if __name__=="__main__":
    unittest.main()
