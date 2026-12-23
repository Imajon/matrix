import random

# Constantes
COLS = 10
ROWS = 14
CELL = 4
BOARD_X = 12
BOARD_Y = 4
LOCK_DELAY = 0.6

SHAPES = {
    'I': [[0, 0, 0, 0], [1, 1, 1, 1], [0, 0, 0, 0], [0, 0, 0, 0]],
    'O': [[1, 1], [1, 1]],
    'T': [[0, 1, 0], [1, 1, 1], [0, 0, 0]],
    'S': [[0, 1, 1], [1, 1, 0], [0, 0, 0]],
    'Z': [[1, 1, 0], [0, 1, 1], [0, 0, 0]],
    'J': [[1, 0, 0], [1, 1, 1], [0, 0, 0]],
    'L': [[0, 0, 1], [1, 1, 1], [0, 0, 0]],
}

COLORS = {
    'I': (0, 255, 255),
    'O': (255, 255, 0),
    'T': (200, 0, 255),
    'S': (0, 255, 0),
    'Z': (255, 0, 0),
    'J': (60, 100, 255),
    'L': (255, 150, 0),
}

PIECES = list(SHAPES.keys())

# État
board = []
current = None
next_type = 'T'
score = 0
lines = 0
level = 1
high_score = 0
game_over = False
state = "TITLE"
drop_timer = 0.0
lock_timer = 0.0
move_dir = 0
move_timer = 0.0
prev_btn = 0
blink = 0.0
title_timer = 0.0
stars = []


def setup():
    global board, current, next_type, score, lines, level, game_over, state
    global drop_timer, lock_timer, move_dir, move_timer, prev_btn, blink, title_timer, stars
    board = [[None] * COLS for _ in range(ROWS)]
    current = None
    next_type = random.choice(PIECES)
    score = 0
    lines = 0
    level = 1
    game_over = False
    state = "TITLE"
    drop_timer = 0.0
    lock_timer = 0.0
    move_dir = 0
    move_timer = 0.0
    prev_btn = 0
    blink = 0.0
    title_timer = 0.0
    stars = [[random.randint(0, 63), random.randint(0, 63)] for _ in range(24)]


def collides(mat, px, py):
    for r in range(len(mat)):
        row = mat[r]
        for c in range(len(row)):
            if row[c]:
                x = px + c
                y = py + r
                if x < 0 or x >= COLS or y >= ROWS:
                    return True
                if y >= 0 and board[y][x] is not None:
                    return True
    return False


def rotate_mat(mat, direction):
    if direction > 0:
        return [list(row) for row in zip(*mat[::-1])]
    return [list(row) for row in zip(*mat)][::-1]


def try_move(dx):
    global lock_timer
    if current is not None and not collides(current['mat'], current['x'] + dx, current['y']):
        current['x'] += dx
        lock_timer = 0.0


def try_rotate(direction):
    global lock_timer
    if current is None:
        return
    mat = rotate_mat(current['mat'], direction)
    for dx, dy in ((0, 0), (-1, 0), (1, 0), (0, -1), (-2, 0), (2, 0)):
        if not collides(mat, current['x'] + dx, current['y'] + dy):
            current['mat'] = mat
            current['x'] += dx
            current['y'] += dy
            lock_timer = 0.0
            return


def spawn_next():
    global current, next_type, drop_timer, lock_timer, game_over, high_score, score
    t = next_type
    next_type = random.choice(PIECES)
    mat = [row[:] for row in SHAPES[t]]
    current = {'mat': mat, 'x': COLS // 2 - len(mat[0]) // 2, 'y': 0, 'type': t}
    drop_timer = 0.0
    lock_timer = 0.0
    if collides(mat, current['x'], 0):
        game_over = True
        if score > high_score:
            high_score = score


def lock_piece():
    global board, score, lines, level, game_over, high_score
    mat = current['mat']
    col = COLORS[current['type']]
    for r in range(len(mat)):
        row = mat[r]
        for c in range(len(row)):
            if row[c]:
                yy = current['y'] + r
                xx = current['x'] + c
                if yy < 0:
                    game_over = True
                elif yy < ROWS and 0 <= xx < COLS:
                    board[yy][xx] = col
    n = 0
    r = ROWS - 1
    while r >= 0:
        if all(board[r]):
            board.pop(r)
            board.insert(0, [None] * COLS)
            n += 1
        else:
            r -= 1
    if n > 0:
        lines += n
        score += (0, 100, 300, 500, 800)[n] * level
        level = 1 + lines // 15
    if game_over:
        if score > high_score:
            high_score = score
        return
    spawn_next()


def hard_drop():
    global score
    while not collides(current['mat'], current['x'], current['y'] + 1):
        current['y'] += 1
        score += 2
    lock_piece()


def start_game():
    global board, score, lines, level, game_over, state, move_dir, move_timer
    board = [[None] * COLS for _ in range(ROWS)]
    score = 0
    lines = 0
    level = 1
    game_over = False
    state = "PLAY"
    move_dir = 0
    move_timer = 0.0
    spawn_next()


def update(btn, dt):
    global drop_timer, lock_timer, move_dir, move_timer, prev_btn, blink, title_timer, game_over, score

    blink += dt
    if blink >= 1.0:
        blink -= 1.0
    title_timer += dt

    if state == "TITLE":
        if btn & A:
            start_game()
        prev_btn = btn
        return

    if game_over:
        if btn & (A | B):
            setup()
        prev_btn = btn
        return

    if current is None:
        prev_btn = btn
        return

    pressed = btn & ~prev_btn

    # Déplacement horizontal avec auto-répétition
    if btn & GAUCHE:
        direction = -1
    elif btn & DROITE:
        direction = 1
    else:
        direction = 0
    if direction != 0:
        if move_dir != direction:
            move_dir = direction
            move_timer = 0.16
            try_move(direction)
        else:
            move_timer -= dt
            steps = 0
            while move_timer <= 0 and steps < 4:
                try_move(direction)
                move_timer += 0.055
                steps += 1
    else:
        move_dir = 0
        move_timer = 0.0

    # Rotations (front montant) et chute rapide
    if pressed & HAUT:
        try_rotate(1)
    if pressed & B:
        try_rotate(-1)
    if pressed & A:
        hard_drop()

    if game_over:
        prev_btn = btn
        return

    # Gravité ralentie pour débutants
    interval = max(0.08, 1.0 - (level - 1) * 0.05)
    if btn & BAS:
        interval = min(interval, 0.06)
    drop_timer += dt
    if drop_timer >= interval:
        drop_timer -= interval
        if not collides(current['mat'], current['x'], current['y'] + 1):
            current['y'] += 1
            lock_timer = 0.0
            if btn & BAS:
                score += 1

    # Verrouillage différé plus long
    if collides(current['mat'], current['x'], current['y'] + 1):
        lock_timer += dt
        if lock_timer >= LOCK_DELAY:
            lock_piece()
    else:
        lock_timer = 0.0

    prev_btn = btn


def draw(fb):
    if state == "TITLE":
        fb.clear((8, 8, 30))
        for i, s in enumerate(stars):
            if (blink * 2 + i * 0.6) % 2 < 1:
                fb.pixel(s[0], s[1], (110, 110, 170))
        for i in range(min(high_score, 64)):
            fb.pixel(i, 0, (255, 255, 0))
        # Logo
        col = (0, 255, 255)
        for dx in range(-2, 3):
            fb.rect(32 + dx * 4 - 2, 16, 4, 4, col)
        for dy in range(1, 4):
            fb.rect(30, 16 + dy * 4, 4, 4, col)
        # Aide visuelle pour débutant : icônes des contrôles
        # Flèche gauche (déplacer)
        fb.pixel(8, 50, (180, 180, 180))
        fb.pixel(9, 49, (180, 180, 180))
        fb.pixel(9, 51, (180, 180, 180))
        fb.pixel(10, 50, (180, 180, 180))
        # Flèche droite (déplacer)
        fb.pixel(18, 50, (180, 180, 180))
        fb.pixel(17, 49, (180, 180, 180))
        fb.pixel(17, 51, (180, 180, 180))
        fb.pixel(16, 50, (180, 180, 180))
        # Flèche haut (tourner)
        fb.pixel(28, 46, (180, 180, 180))
        fb.pixel(27, 47, (180, 180, 180))
        fb.pixel(29, 47, (180, 180, 180))
        fb.pixel(28, 48, (180, 180, 180))
        fb.pixel(28, 49, (180, 180, 180))
        # Bouton A (chute rapide) - carré vert clignotant
        if blink < 0.5:
            fb.rect(40, 47, 6, 6, (0, 255, 0))
        # Bouton B (tourner inverse) - croix rouge
        fb.rect(52, 49, 5, 1, (255, 80, 80))
        fb.rect(54, 47, 1, 5, (255, 80, 80))
        # Bas (accélérer) - petit triangle vers le bas
        fb.pixel(32, 56, (150, 150, 150))
        fb.pixel(31, 55, (150, 150, 150))
        fb.pixel(33, 55, (150, 150, 150))
        return

    bg = 10 + min(20, (level - 1) * 2)
    fb.clear((0, 0, bg))

    # HUD : score (haut, rouge), niveau (haut droite, bleu), lignes (bas, vert), record (gauche, jaune)
    sw = min(64, score)
    if sw > 0:
        fb.rect(0, 0, sw, 2, (255, 70, 70))
    lw = min(40, level * 4)
    fb.rect(64 - lw, 2, lw, 1, (70, 130, 255))
    lnb = min(64, lines * 2)
    if lnb > 0:
        fb.rect(0, 62, lnb, 2, (0, 220, 80))
    hh = min(56, high_score)
    if hh > 0:
        fb.rect(2, 60 - hh, 2, hh, (220, 220, 60))

    bx, by = BOARD_X, BOARD_Y
    frame = (70, 70, 110)
    fb.rect(bx - 1, by - 1, COLS * CELL + 2, 1, frame)
    fb.rect(bx - 1, by + ROWS * CELL, COLS * CELL + 2, 1, frame)
    fb.rect(bx - 1, by, 1, ROWS * CELL, frame)
    fb.rect(bx + COLS * CELL, by, 1, ROWS * CELL, frame)

    # Cellules verrouillées
    for r in range(ROWS):
        row = board[r]
        for c in range(COLS):
            col = row[c]
            if col is not None:
                x = bx + c * CELL
                y = by + r * CELL
                fb.rect(x, y, CELL, CELL, col)
                fb.rect(x + 1, y + 1, CELL - 2, CELL - 2,
                        (min(255, col[0] + 60), min(255, col[1] + 60), min(255, col[2] + 60)))

    if current is not None and not game_over:
        mat = current['mat']
        px = current['x']
        py = current['y']
        # Fantôme (position d'atterrissage)
        gy = py
        while not collides(mat, px, gy + 1):
            gy += 1
        gcol = (45, 45, 80)
        for r in range(len(mat)):
            row = mat[r]
            for c in range(len(row)):
                if row[c]:
                    yy = gy + r
                    if yy >= 0:
                        x = bx + (px + c) * CELL
                        y = by + yy * CELL
                        fb.pixel(x, y, gcol)
                        fb.pixel(x + CELL - 1, y, gcol)
                        fb.pixel(x, y + CELL - 1, gcol)
                        fb.pixel(x + CELL - 1, y + CELL - 1, gcol)
        # Pièce courante
        col = COLORS[current['type']]
        hi = (min(255, col[0] + 70), min(255, col[1] + 70), min(255, col[2] + 70))
        for r in range(len(mat)):
            row = mat[r]
            for c in range(len(row)):
                if row[c]:
                    yy = py + r
                    if yy >= 0:
                        x = bx + (px + c) * CELL
                        y = by + yy * CELL
                        fb.rect(x, y, CELL, CELL, col)
                        fb.rect(x + 1, y + 1, CELL - 2, CELL - 2, hi)

    # Aperçu de la pièce suivante
    fb.rect(53, 5, 11, 11, (40, 40, 70))
    mat = SHAPES[next_type]
    h = len(mat)
    w = len(mat[0])
    x0 = 53 + (11 - w * 2) // 2
    y0 = 5 + (11 - h * 2) // 2
    col = COLORS[next_type]
    for r in range(h):
        row = mat[r]
        for c in range(w):
            if row[c]:
                fb.rect(x0 + c * 2, y0 + r * 2, 2, 2, col)

    # Game over
    if game_over and blink < 0.5:
        fb.rect(28, 28, 8, 8, (255, 0, 0))
        fb.rect(30, 26, 4, 12, (255, 0, 0))
        fb.rect(26, 30, 12, 4, (255, 0, 0))
