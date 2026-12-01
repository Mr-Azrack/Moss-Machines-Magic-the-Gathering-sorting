from .base import CameraPluginBase
import platform
import cv2


class Plugin(CameraPluginBase):
    name = 'camera'

    def __init__(self):
        self.cap = None

    def open(self, device=0):
        # DirectShow exposes the camera's manual exposure control on Windows.
        if platform.system().lower() == 'windows':
            self.cap = cv2.VideoCapture(device, cv2.CAP_DSHOW)
            if self.cap and self.cap.isOpened():
                try:
                    self.cap.set(cv2.CAP_PROP_EXPOSURE, -8.0)
                except Exception:
                    pass
                return True
            if self.cap:
                self.cap.release()

        # Keep the original backend as a fallback for other drivers/platforms.
        self.cap = cv2.VideoCapture(device)
        return bool(self.cap and self.cap.isOpened())

    def read(self):
        if not self.cap:
            return False, None
        return self.cap.read()

    def close(self):
        if self.cap:
            try:
                self.cap.release()
            except Exception:
                pass
            self.cap = None
