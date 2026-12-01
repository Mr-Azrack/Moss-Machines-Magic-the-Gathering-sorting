"""Server-authoritative MOSS sort decision adapter.

The client only crops the physical card image and sends it with the selected
sort mode. It never fingerprints, matches, checks inventory, or assigns a bin.
"""
import base64
import json
import os
from pathlib import Path
import subprocess
import uuid

import cv2
import requests

from .base import RecognitionPluginBase

ENDPOINT = os.environ.get(
    "MOSS_SORT_ENDPOINT",
    "https://vps143818.inmotionhosting.com/api/v2/sort-decision",
)
RESULT_ENDPOINT = os.environ.get(
    "MOSS_RESULT_ENDPOINT",
    "https://vps143818.inmotionhosting.com/api/v2/sort-result",
)
DEVICE_ID = "MOSS-SORTER-01"


class Plugin(RecognitionPluginBase):
    name = "recognition"

    def __init__(self):
        self.key = None

    def _lookup_key(self):
        if self.key:
            return self.key
        key = os.environ.get("MOSS_LOOKUP_KEY", "").strip()
        if not key and os.name == "nt":
            script = r"""
$ErrorActionPreference = 'Stop'
$p = Join-Path $env:LOCALAPPDATA 'MOSS\Hosted\lookup.dpapi'
if (-not (Test-Path -LiteralPath $p)) { exit 3 }
$s = Get-Content -LiteralPath $p | ConvertTo-SecureString
$b = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($s)
try { [Runtime.InteropServices.Marshal]::PtrToStringBSTR($b) }
finally { [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($b) }
"""
            result = subprocess.run(
                ["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script],
                check=True, capture_output=True, text=True, timeout=8,
            )
            key = result.stdout.strip()
        if len(key) != 64 or any(c not in "0123456789abcdef" for c in key):
            raise RuntimeError("The protected MOSS server credential is unavailable.")
        self.key = key
        return key

    @staticmethod
    def _card_crop(frame, card_approx, scanner):
        if card_approx is None:
            raise RuntimeError("No card outline is available.")
        crop = scanner._get_perspective_corrected_card(frame, card_approx)
        if crop is None:
            raise RuntimeError("The card could not be cropped.")
        if crop.shape[1] > crop.shape[0]:
            crop = cv2.rotate(crop, cv2.ROTATE_90_CLOCKWISE)
        height, width = crop.shape[:2]
        if (width, height) == (793, 1091):
            crop = crop[24:1067, 24:769]
        elif (width, height) != (745, 1043):
            raise RuntimeError(f"Unexpected camera crop size: {width}x{height}")
        ok, encoded = cv2.imencode(".jpg", crop, [int(cv2.IMWRITE_JPEG_QUALITY), 92])
        if not ok:
            raise RuntimeError("The camera crop could not be encoded.")
        return base64.b64encode(encoded.tobytes()).decode("ascii")

    def recognize(self, frame, card_approx, scanner, sort_mode=None, threshold=1000000, game="Magic: The Gathering"):
        if str(game).strip().lower() not in ("magic", "mtg", "magic: the gathering"):
            raise RuntimeError("Server-side sorting is currently configured for Magic: The Gathering only.")
        if not sort_mode:
            raise RuntimeError("Choose a server sort mode before scanning.")
        request_id = uuid.uuid4().hex
        payload = {
            "game": "magic",
            "image_base64": self._card_crop(frame, card_approx, scanner),
            "footer_at_frame_edge": False,
            "sort_mode": str(sort_mode),
            "threshold": float(threshold),
            "request_id": request_id,
            "device_id": DEVICE_ID,
        }
        response = requests.post(
            ENDPOINT,
            data=json.dumps(payload, separators=(",", ":")),
            headers={"X-MOSS-Lookup-Key": self._lookup_key(),
                     "Content-Type": "application/json", "Accept": "application/json"},
            timeout=(4, 25), allow_redirects=False,
        )
        if response.status_code != 200:
            raise RuntimeError(f"Server decision unavailable (HTTP {response.status_code}).")
        result = response.json()
        if (not isinstance(result, dict) or result.get("schema_version") != 1
                or result.get("request_id") != request_id
                or result.get("device_id") != DEVICE_ID):
            raise RuntimeError("Server decision did not match this scan.")
        decision = result.get("decision") or {}
        if (result.get("status") != "route"
                or decision.get("authorized") is not True
                or result.get("advisory_only") is not False
                or str(decision.get("sort_mode", "")).strip().casefold() != str(sort_mode).strip().casefold()
                or not isinstance(decision.get("destination"), str)):
            return {
                "server_authority": True, "authorized": False,
                "request_id": request_id, "status": result.get("status", "review"),
                "reason": decision.get("reason") or result.get("status", "review"),
                "candidate": result.get("candidate"),
                "sort_mode": sort_mode,
                "review_scan_id": result.get("review_scan_id"),
                "reject_destination": result.get("reject_destination"),
            }
        candidate = result.get("candidate")
        if (not isinstance(candidate, dict)
                or not str(candidate.get("product_id", "")).isdigit()
                or not candidate.get("name") or not candidate.get("set")
                or not candidate.get("collector_number")):
            raise RuntimeError("Server returned an incomplete card identity.")
        return {
            "server_authority": True, "authorized": True,
            "request_id": request_id, "candidate": candidate,
            "destination": decision["destination"], "sort_mode": sort_mode,
            "catalog_version": result.get("catalog_version"),
        }

    def report_sort_result(self, request_id, completed, note="", shadow=False):
        response = requests.post(
            RESULT_ENDPOINT,
            json={"request_id": request_id, "completed": bool(completed), "note": str(note)[:200], "shadow": bool(shadow)},
            headers={"X-MOSS-Lookup-Key": self._lookup_key(),
                     "Accept": "application/json"},
            timeout=(4, 8), allow_redirects=False,
        )
        if response.status_code != 200:
            raise RuntimeError(f"Server sort log unavailable (HTTP {response.status_code}).")
        return response.json()
