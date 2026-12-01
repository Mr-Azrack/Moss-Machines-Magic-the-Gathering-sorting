"""Regression: a sort must never extend serial's per-byte timeout."""
import ast
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ast.parse((ROOT / "sorter_gui_main.py").read_text(encoding="utf-8"))
CLASS = next(n for n in SOURCE.body if isinstance(n, ast.ClassDef)
             and n.name == "ScannerGUI")
METHOD = next(n for n in CLASS.body if isinstance(n, ast.FunctionDef)
              and n.name == "_send_arduino")


class Base:
    def _send_arduino(self, command):
        self.last_command = command
        return "recorded:" + command


class SerialWithProtectedTimeout:
    def __init__(self):
        self._timeout = 0.25
    @property
    def timeout(self):
        return self._timeout
    @timeout.setter
    def timeout(self, value):
        raise AssertionError("Per-read serial timeout must not change")


class FakeScanner:
    def __init__(self):
        self.ser = SerialWithProtectedTimeout()


compiled_class = ast.ClassDef(
    name="TestGUI", bases=[ast.Name(id="Base", ctx=ast.Load())],
    keywords=[], body=[METHOD], decorator_list=[])
module = ast.fix_missing_locations(ast.Module(body=[compiled_class], type_ignores=[]))
namespace = {
    "Base": Base,
    "_CONTROL_COMMANDS": {"StartMachine", "QuerySensors", "StopMachine"},
    "_CONTROL_PREFIXES": ("SetMotor,", "SetParam,", "CalibrateX1"),
}
exec(compile(module, str(ROOT / "sorter_gui_main.py"), "exec"), namespace)
GUI = namespace["TestGUI"]


class SerialTimeoutRegression(unittest.TestCase):
    def test_reject_does_not_extend_per_read_timeout(self):
        app = GUI()
        app.scanner = FakeScanner()
        self.assertEqual(app._send_arduino("RejectCard"), "recorded:Sort,RejectCard")
        self.assertEqual(app.scanner.ser.timeout, 0.25)

    def test_control_commands_remain_unmodified(self):
        app = GUI()
        app.scanner = FakeScanner()
        self.assertEqual(app._send_arduino("QuerySensors"), "recorded:QuerySensors")
        self.assertEqual(app._send_arduino("StopMachine"), "recorded:StopMachine")

    def test_set_code_uses_explicit_sort_framing(self):
        app = GUI()
        app.scanner = FakeScanner()
        self.assertEqual(app._send_arduino("FDN"), "recorded:Sort,FDN")


if __name__ == "__main__":
    unittest.main()
