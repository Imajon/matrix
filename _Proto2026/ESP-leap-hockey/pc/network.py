# Copyright 2026 Studio EYA. All rights reserved.
"""
Encodage + envoi UDP de la position de la main vers les modules ESP32.

Protocole binaire compact, little-endian, taille fixe (17 octets). La
simulation de fumée tourne entièrement sur l'ESP32 — le PC ne fait que
transmettre la position/présence de la main, pas une grille de pixels.

    seq           uint32   numéro de frame
    canvas_w      uint16   largeur du terrain virtuel global
    canvas_h      uint16   hauteur du terrain virtuel global
    hand_x        float32
    hand_y        float32
    hand_present  uint8
"""

import socket
import struct

import config
from leap_client import HandState

STRUCT_FMT = "<IHHffB"
PACKET_SIZE = struct.calcsize(STRUCT_FMT)


class Sender:
    def __init__(self, ip=config.ESP32_IP, port=config.ESP32_PORT):
        self.addr = (ip, port)
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.seq = 0

    def send(self, hand: HandState):
        packet = struct.pack(
            STRUCT_FMT,
            self.seq & 0xFFFFFFFF,
            config.CANVAS_W,
            config.CANVAS_H,
            float(hand.x), float(hand.y),
            1 if hand.present else 0,
        )
        assert len(packet) == PACKET_SIZE
        self.sock.sendto(packet, self.addr)
        self.seq += 1

    def close(self):
        self.sock.close()
