# Copyright 2026 Studio EYA. All rights reserved.
"""Point d'entrée : Leap Motion (1 main) -> UDP vers ESP32 (simulation de fumée)."""

import logging
import time

import config
from leap_client import LeapClient
from network import Sender

logging.basicConfig(level=logging.INFO, format="%(levelname)s %(message)s")
logger = logging.getLogger(__name__)


def main():
    leap = LeapClient()
    logger.info("Connexion au service Leap Motion...")
    leap.connect()
    logger.info("Connecté.")

    sender = Sender()

    period = 1.0 / config.FPS
    last_t = time.perf_counter()
    last_debug_t = 0.0
    DEBUG_PERIOD = 0.5

    try:
        while True:
            now = time.perf_counter()
            dt = now - last_t
            last_t = now

            hand = leap.read_hand()
            sender.send(hand)

            if now - last_debug_t >= DEBUG_PERIOD:
                last_debug_t = now
                raw = leap.debug_raw_hands()
                logger.info(
                    f"mains brutes: {raw} | main suivie present={hand.present} pos=({hand.x:.1f},{hand.y:.1f})"
                )

            elapsed = time.perf_counter() - now
            time.sleep(max(0.0, period - elapsed))
    except KeyboardInterrupt:
        pass
    finally:
        sender.close()
        leap.disconnect()


if __name__ == "__main__":
    main()
