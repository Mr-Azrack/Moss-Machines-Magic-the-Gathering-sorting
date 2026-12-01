"""Regression checks for fixed lower carry plane and ramped XY travel.

These complement the native motion-profile test and Arduino compilation.
They do not certify physical positioning or card retention.
"""
from pathlib import Path
import unittest

source = (Path(__file__).resolve().parents[1] / 'Main' / 'Main.ino').read_text(encoding='utf-8')


def body_between(start_token, end_token):
    first = source.index(start_token)
    second = source.index(end_token, first + len(start_token))
    return source[first:second]


class CarryHeightTests(unittest.TestCase):
    def test_release_never_moves_z(self):
        release = body_between('boolean releaseCardAtTravelHeight()', '\nboolean pick(')
        self.assertNotIn('Move1(', release)
        self.assertNotIn('dropSteps', release)
        self.assertIn('zPositionSteps != CARRY_DEPTH_STEPS', release)
        self.assertIn('StopMachine()', release)

    def test_existing_release_sequence_preserved(self):
        release = body_between('boolean releaseCardAtTravelHeight()', '\nboolean pick(')
        actions = [
            'stopVacuum1()',
            'delayWithStop(100)',
            'digitalWrite(Vacuum2, HIGH)',
            'delayWithStop(VACUUM_BLOWOFF_PULSE_MS)',
            'digitalWrite(Vacuum2, LOW)',
            'delayWithStop(DROP_SETTLE_MS)',
        ]
        last = -1
        for action in actions:
            with self.subTest(action=action):
                pos = release.index(action, last + 1)
                self.assertGreater(pos, last)
                last = pos
        self.assertNotIn('MotorsOnOff(', release)

    def test_pickup_retains_normal_depth_control(self):
        pickup = body_between('boolean pick(long steps, long liftSteps)', '\nboolean moveFromEndstopsToPickupXY()')
        self.assertIn('Move1(0, steps, zspeed, false)', pickup)
        self.assertIn('Move1(1, liftSteps, zespeed, false)', pickup)
        self.assertIn('ReadRange(3)', pickup)
        self.assertIn('zPositionSteps != CARRY_DEPTH_STEPS', pickup)

    def test_carry_then_coordinated_outbound_release_return_and_raise(self):
        tray = body_between('void Tray(short var)', '\nvoid Move4(')
        lift = tray.index('if (!pick(pickupSteps, liftSteps))')
        height_check = tray.index('if (zPositionSteps != CARRY_DEPTH_STEPS)', lift)
        outbound = tray.index('MoveTrayXY(moveToDirectionX, moveToDirectionY, absX, absY, false)', height_check)
        release = tray.index('releaseCardAtTravelHeight()', outbound)
        inbound = tray.index('MoveTrayXY(moveBackDirectionX, moveBackDirectionY, absX, absY, true)', release)
        return_z = tray.index('Move1(1, returnSteps, zespeed, false)', inbound)
        self.assertEqual([lift, height_check, outbound, release, inbound, return_z],
                         sorted([lift, height_check, outbound, release, inbound, return_z]))
        self.assertNotIn('Move1(', tray[outbound:inbound])
        self.assertNotIn('Move4(', tray)
        self.assertIn('if (zPositionSteps != 0)', tray[return_z:])
        # Missing coordinate entries are intentional center row/column zeroes.
        self.assertNotIn('!xFound || !yFound', tray)

    def test_automatic_xy_preserves_motor_pairing_and_both_limits(self):
        xy = body_between('boolean MoveTrayXY(', '\nboolean stopAtTrayXLimit(')
        for token in ('zPositionSteps != CARRY_DEPTH_STEPS', 'checkEmergencyStop()',
                      'stopAtTrayXLimit(xLimit)', 'stopAtTrayYLimit(yLimit)',
                      'digitalWrite(E0dir, !dirX)', 'digitalWrite(E1dir, dirY)',
                      'CoordinatedXY dda', 'ramp.delayAt(i, dda.ticks)'):
            self.assertIn(token, xy)

    def test_z_ramp_only_automatic_and_guards_unchanged(self):
        z = body_between('void Move1(boolean dir,', '\nvoid PrintLCD(')
        for token in ('machineStarted && !seekingUpper', 'Z_SOFT_MAX_STEPS - zPositionSteps',
                      'steps > zPositionSteps', 'stopAtUpperZLimit(seekingUpper)',
                      'checkEmergencyStop()', 'Z_DOWN_SLOW_TAIL_STEPS',
                      'ramp.delayAt(i, steps, slowTail)'):
            self.assertIn(token, z)

    def test_obsolete_drop_distance_removed(self):
        self.assertNotIn('initial_drop_distance', source)
        self.assertNotIn('pick(dropSteps', source)
        self.assertIn('EC_Z_TRAVEL_HEIGHT', source)


if __name__ == '__main__':
    unittest.main()
