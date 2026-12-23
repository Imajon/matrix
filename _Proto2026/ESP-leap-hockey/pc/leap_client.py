# Copyright 2026 Studio EYA. All rights reserved.
"""
Client Leap Motion — un seul capteur, une seule main suivie.

Protocole WebSocket legacy du service Ultraleap (ws://localhost:6437/v6.json).
La main est "verrouillée" par son id Leap dès qu'elle apparaît, et reste
suivie tant qu'elle est visible — évite les sauts si une deuxième main entre
brièvement dans le champ du capteur.
"""

import json
import logging
import threading
import time
from dataclasses import dataclass

import numpy as np

import config

logger = logging.getLogger(__name__)

try:
    import websocket
    WEBSOCKET_AVAILABLE = True
except ImportError:
    WEBSOCKET_AVAILABLE = False


@dataclass
class HandState:
    present: bool = False
    x: float = 0.0   # 0..CANVAS_W
    y: float = 0.0   # 0..CANVAS_H


def _ema(prev, new, alpha):
    return alpha * new + (1.0 - alpha) * prev


class LeapClient:
    def __init__(self):
        if not WEBSOCKET_AVAILABLE:
            raise RuntimeError("pip install websocket-client")

        self._ws = None
        self._thread = None
        self._lock = threading.Lock()
        self._raw_hands = []
        self._connected = False

        self._locked_id = None
        self._smooth = np.array([0.0, 0.0])  # nx, ny normalisés (-1..1 / -1..1)

    def connect(self, timeout=5.0):
        self._ws = websocket.WebSocketApp(
            config.LEAP_WS_URL,
            on_open=self._on_open,
            on_message=self._on_message,
            on_error=self._on_error,
            on_close=self._on_close,
        )
        self._thread = threading.Thread(
            target=self._ws.run_forever, kwargs={"reconnect": 2}, daemon=True
        )
        self._thread.start()

        deadline = time.time() + timeout
        while time.time() < deadline:
            if self._connected:
                return
            time.sleep(0.05)
        raise ConnectionError(
            "Connexion WebSocket Leap Motion impossible (ws://localhost:6437).\n"
            "Vérifie que le service Ultraleap tourne et que 'Allow Web Apps' est activé."
        )

    def disconnect(self):
        if self._ws:
            self._ws.close()

    def _on_open(self, ws):
        self._connected = True
        logger.info("Leap WebSocket connecté.")
        ws.send(json.dumps({"background": True}))

    def _on_message(self, ws, message):
        try:
            data = json.loads(message)
        except json.JSONDecodeError:
            return
        hands = data.get("hands", [])
        with self._lock:
            self._raw_hands = hands

    def _on_error(self, ws, error):
        logger.debug(f"Leap WS erreur: {error}")
        self._connected = False

    def _on_close(self, ws, code, msg):
        self._connected = False
        with self._lock:
            self._raw_hands = []

    # ── Diagnostic ───────────────────────────────────────────────────────────

    def debug_raw_hands(self) -> list:
        with self._lock:
            hands = list(self._raw_hands)
        out = []
        for h in hands:
            x_mm, y_mm, z_mm = h.get("palmPosition", [0.0, 0.0, 0.0])
            out.append({
                "id": h.get("id"),
                "x_mm": round(x_mm, 1),
                "y_mm": round(y_mm, 1),
                "z_mm": round(z_mm, 1),
            })
        return out

    # ── Lecture haut niveau ─────────────────────────────────────────────────

    def read_hand(self) -> HandState:
        with self._lock:
            hands = list(self._raw_hands)

        h = None
        if self._locked_id is not None:
            h = next((hh for hh in hands if hh.get("id") == self._locked_id), None)
            if h is None:
                self._locked_id = None

        if h is None and hands:
            h = hands[0]
            self._locked_id = h.get("id")

        state = HandState()
        if h is not None:
            x_mm, y_mm, z_mm = h.get("palmPosition", [0.0, 0.0, 0.0])
            state.present = (
                config.HAND_PRESENT_MIN_Y_MM <= y_mm <= config.HAND_PRESENT_MAX_Y_MM
            )
            if state.present:
                nx = x_mm / config.HAND_X_RANGE_MM       # -1..1
                ny = z_mm / config.HAND_Z_RANGE_MM        # 0..1 profondeur

                if config.INVERT_HAND_X:
                    nx = -nx
                if config.INVERT_HAND_Y:
                    ny = 1.0 - ny

                nx = max(-1.0, min(1.0, nx))
                ny = max(0.0, min(1.0, ny))

                target = np.array([nx, ny])
                self._smooth = _ema(self._smooth, target, config.SMOOTHING_ALPHA)

        nx_s, ny_s = self._smooth
        state.x = (nx_s + 1.0) / 2.0 * (config.CANVAS_W - 1)
        state.y = ny_s * (config.CANVAS_H - 1)
        return state
