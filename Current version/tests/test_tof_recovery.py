"""Static guards for bounded stationary VL6180X recovery."""
from pathlib import Path
import unittest
SOURCE=(Path(__file__).resolve().parents[1]/'Main'/'Main.ino').read_text(encoding='utf-8')

def body(start,end):
    i=SOURCE.index(start)
    return SOURCE[i:SOURCE.index(end,i+len(start))]

class TofRecovery(unittest.TestCase):
    def test_original_stop_then_read_and_wire_errors(self):
        b=body('bool tofRead8(', 'bool tofWrite8(')
        self.assertLess(b.index('Wire.endTransmission(true)'),b.index('Wire.requestFrom('))
        self.assertIn('Wire.getWireTimeoutFlag()',b)
        self.assertNotIn('endTransmission(false)',b)
    def test_bounded_wait_and_stop(self):
        b=body('bool tofWaitBit(', 'bool tofCheckIdentity(')
        self.assertIn('millis() - start < 500UL',b)
        self.assertIn('checkEmergencyStop()',b)
    def test_fresh_range_and_reset_check(self):
        b=body('bool tofReadSingle(', 'void tofLogFault(')
        self.assertLess(b.index('stale range interrupt'),b.index('VL6180X_REG_SYSRANGE_START'))
        self.assertLess(b.index('VL6180X_REG_SYSRANGE_START'),b.index('tofWaitBit(VL6180X_REG_RESULT_INTERRUPT_STATUS_GPIO'))
        self.assertIn('rangeStatus != VL6180X_ERROR_NONE',b)
        self.assertIn('value == 0 || value == 255',b)
        self.assertIn('tofCheckIdentity()',b)
        self.assertIn('sensor reset; power cycle required',SOURCE)
    def test_only_two_attempts_and_no_motion(self):
        b=SOURCE[SOURCE.index('bool ReadRange(byte var1) {'):]
        self.assertIn('attempt < 2',b)
        self.assertIn('tofReadSingle(first, requireValid)',b)
        self.assertIn('tofReadSingle(second, requireValid)',b)
        self.assertIn('tofRecovered=1',b)
        self.assertIn('Wire.setWireTimeout(25000UL, true)',b)
        self.assertIn('checkEmergencyStop()',b)
        self.assertIn('loadingRecoveryRequired = true;',b)
        self.assertIn('StopMachine()',b)
        self.assertNotIn('Move1(',b)
        self.assertNotIn('Move4(',b)
        self.assertNotIn('MoveTrayXY(',b)
    def test_sort_cannot_continue_on_failed_measurement(self):
        self.assertIn('if (!ReadRange(1)) return;',body('void Tray(short var)', '\nvoid Move4('))
        self.assertIn('if (!ReadRange(3)) return false;',body('boolean pick(', '\nboolean moveFromEndstopsToPickupXY('))
    def test_status_unknown_never_averages_sentinel(self):
        self.assertIn('if (!requireValid && (first == 255 || second == 255)) first = second = 255;',SOURCE)
