"""Verify STOP never announces success without checking the controller."""
import ast
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
tree = ast.parse((ROOT / "sorter_gui_main.py").read_text(encoding="utf-8"))
cls = next(n for n in tree.body if isinstance(n, ast.ClassDef) and n.name == "ScannerGUI")
method = next(n for n in cls.body if isinstance(n, ast.FunctionDef)
              and n.name == "stop_machine")


class StopStateSafety(unittest.TestCase):
    def test_delegates_to_verified_stop(self):
        class Base:
            def stop_machine(self):
                self.reconciled = True
                return "verified_stop"

        class_expr = ast.ClassDef(name="TestGUI", bases=[ast.Name(id="Base", ctx=ast.Load())],
                                  keywords=[], body=[method], decorator_list=[])
        module = ast.fix_missing_locations(ast.Module(body=[class_expr], type_ignores=[]))
        context = {"Base": Base}
        exec(compile(module, str(ROOT / "sorter_gui_main.py"), "exec"), context)
        gui = context["TestGUI"]()
        self.assertEqual(gui.stop_machine(), "verified_stop")
        self.assertTrue(gui.reconciled)


if __name__ == "__main__":
    unittest.main()
