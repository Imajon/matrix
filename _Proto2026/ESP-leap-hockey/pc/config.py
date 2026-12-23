# Copyright 2026 Studio EYA. All rights reserved.
"""Configuration centrale — fumée vivante perturbée par la main (1 joueur, 1 capteur)."""

# ──────────────────────────────────────────────────────────────────────────────
# Canvas virtuel global (modulable : agrandir pour chaîner des matrices)
# ──────────────────────────────────────────────────────────────────────────────
CANVAS_W = 64
CANVAS_H = 64

# ──────────────────────────────────────────────────────────────────────────────
# Réseau
# ──────────────────────────────────────────────────────────────────────────────
ESP32_IP = "192.168.1.42"
ESP32_PORT = 5005
FPS = 60

# ──────────────────────────────────────────────────────────────────────────────
# Leap Motion — un seul capteur, une seule main suivie.
# ──────────────────────────────────────────────────────────────────────────────
LEAP_WS_URL = "ws://localhost:6437/v6.json"

# Hauteur (mm) au-dessus du capteur considérée comme "main présente".
HAND_PRESENT_MIN_Y_MM = 40.0
HAND_PRESENT_MAX_Y_MM = 450.0

# Mapping main Leap (mm) -> position sur tout le canvas (px). À calibrer selon
# le montage physique (capteur à plat, face vers le haut, sous la matrice).
#   - hand_x (gauche/droite vu du capteur) -> canvas X
#   - hand_z (avant/arrière, profondeur)   -> canvas Y
HAND_X_RANGE_MM = 150.0   # +/- mm de hand_x mappés sur 0..CANVAS_W
HAND_Z_RANGE_MM = 200.0   # mm de profondeur mappés sur 0..CANVAS_H
INVERT_HAND_X = False
INVERT_HAND_Y = False

SMOOTHING_ALPHA = 0.35   # EMA lissage position main (0..1, plus haut = plus réactif)
