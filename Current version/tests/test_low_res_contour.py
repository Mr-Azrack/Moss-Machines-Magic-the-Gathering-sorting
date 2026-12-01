"""Regression tests for low-resolution USB capture contour detection."""
import ast
from pathlib import Path
import unittest

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
source = ast.parse((ROOT / "optimized_scanner.py").read_text(encoding="utf-8"))
scanner_class = next(node for node in source.body if isinstance(node, ast.ClassDef)
                     and node.name == "OptimizedCardScanner")
method = next(node for node in scanner_class.body if isinstance(node, ast.FunctionDef)
              and node.name == "_find_card_contour")
module = ast.fix_missing_locations(ast.Module(body=[method], type_ignores=[]))
namespace = {"cv2": cv2}
exec(compile(module, "optimized_scanner.py", "exec"), namespace)


class TestContour(unittest.TestCase):
    def setUp(self):
        self.detect = lambda image: namespace["_find_card_contour"](None, image)

    def test_blank_low_res_rejected(self):
        frame = np.full((120, 160, 3), 205, np.uint8)
        self.assertIsNone(self.detect(frame))

    def test_small_centered_card_detectable(self):
        frame = np.full((120, 160, 3), 195, np.uint8)
        cv2.rectangle(frame, (35, 4), (120, 115), (22, 22, 22), -1)
        cv2.rectangle(frame, (39, 9), (116, 110), (105, 135, 142), -1)
        quad = self.detect(frame)
        self.assertIsNotNone(quad, "160x120 card should be found")
        self.assertEqual(len(quad), 4)
        self.assertGreater(cv2.contourArea(quad), 3000)

    def test_real_camera_observation(self):
        sample = Path(r"D:\MOSS_Diagnostics\camera_observation_20261112.jpg")
        if not sample.exists():
            self.skipTest("Capture sample not available on this machine")
        frame = cv2.imread(str(sample))
        quad = self.detect(frame)
        self.assertIsNotNone(quad, "Real UC60 frame should contain valid card")
        self.assertGreater(cv2.contourArea(quad), 3000)


if __name__ == "__main__":
    unittest.main()
