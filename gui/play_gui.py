import os
os.environ.setdefault("SDL_VIDEO_WINDOW_POS", "150,100")

import subprocess
import sys
import pygame

SQ_SIZE = 80
BOARD_PX = SQ_SIZE * 8
PANEL_W = 280
WIDTH, HEIGHT = BOARD_PX + PANEL_W, BOARD_PX

LIGHT_SQ = (238, 238, 210)
DARK_SQ = (118, 150, 86)
SEL_COLOR = (246, 246, 105, 160)
LEGAL_DOT = (40, 40, 40, 110)
FREEZE_OVERLAY = (70, 170, 255, 115)
JUMP_RING = (255, 195, 0)

PIECE_LABELS = {
    "P": ("P", True), "N": ("N", True), "B": ("B", True),
    "R": ("R", True), "Q": ("Q", True), "K": ("K", True),
    "p": ("P", False), "n": ("N", False), "b": ("B", False),
    "r": ("R", False), "q": ("Q", False), "k": ("K", False),
}


def sq_name(sq: int) -> str:
    return f"{chr(ord('a') + (sq % 8))}{1 + (sq // 8)}"


class EngineClient:
    def __init__(self, exe_path: str):
        self.proc = subprocess.Popen(
            [exe_path, "--gui"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True,
            bufsize=1,
        )
        self.state = {}
        self._read_state()

    def _read_state(self):
        s1 = self.proc.stdout.readline().strip().split("|")
        s2 = self.proc.stdout.readline().strip().split("|")
        s3 = self.proc.stdout.readline().strip().split("|")
        self.state = {
            "board": s1[1],
            "turn": s1[2],
            "frozen_mask": int(s1[3]),
            "jump_sq": int(s1[4]),
            "w_freeze": (int(s1[5]), int(s1[6])),
            "w_jump": (int(s1[7]), int(s1[8])),
            "b_freeze": (int(s1[9]), int(s1[10])),
            "b_jump": (int(s2[1]), int(s2[2])),
            "status": s2[3],
            "legal": s3[1:] if len(s3) > 1 else [],
        }

    def send(self, cmd: str):
        self.proc.stdin.write(cmd + "\n")
        self.proc.stdin.flush()
        if cmd != "quit":
            self._read_state()


def main():
    exe_path = sys.argv[1] if len(sys.argv) > 1 else "./build/spell_chess"
    eng = EngineClient(exe_path)

    pygame.init()
    screen = pygame.display.set_mode((WIDTH, HEIGHT))
    pygame.display.set_caption("Spell Chess Engine — C++23 + Pygame")
    clock = pygame.time.Clock()
    piece_font = pygame.font.SysFont("dejavusans", 42, bold=True)
    banner_font = pygame.font.SysFont("dejavusans", 28, bold=True)
    ui_font = pygame.font.SysFont("dejavusans", 18)
    small_font = pygame.font.SysFont("dejavusans", 14)

    selected_sq = None
    spell_mode = None       # None, "freeze", or "jump"
    spell_target = None     # square name like "e4"
    bot_auto = True

    running = True
    while running:
        st = eng.state
        game_over = st["status"] != "ongoing"

        if not game_over and bot_auto and st["turn"] == "b":
            eng.send("bot")
            continue

        prefix = ""
        if spell_mode and spell_target:
            prefix = f"{spell_mode} {spell_target} "
        matching_moves = [m for m in st["legal"] if m.startswith(prefix)]
        if not prefix:
            matching_moves = [m for m in st["legal"] if not m.startswith(("freeze ", "jump "))]

        legal_dests = set()
        if not game_over and selected_sq is not None:
            from_str = sq_name(selected_sq)
            for m in matching_moves:
                base = m.split()[-1]
                if base.startswith(from_str):
                    legal_dests.add(base[2:4])

        for event in pygame.event.get():
            if event.type == pygame.QUIT:
                running = False
            elif event.type == pygame.KEYDOWN:
                if event.key == pygame.K_u:
                    eng.send("undo")
                    selected_sq, spell_mode, spell_target = None, None, None
                elif event.key == pygame.K_r:
                    eng.send("reset")
                    selected_sq, spell_mode, spell_target = None, None, None
                elif event.key == pygame.K_b:
                    bot_auto = not bot_auto
                elif not game_over and event.key == pygame.K_f:
                    spell_mode = None if spell_mode == "freeze" else "freeze"
                    spell_target = None
                elif not game_over and event.key == pygame.K_j:
                    spell_mode = None if spell_mode == "jump" else "jump"
                    spell_target = None
            elif not game_over and event.type == pygame.MOUSEBUTTONDOWN and event.button == 1:
                mx, my = event.pos
                if mx < BOARD_PX:
                    file_idx = mx // SQ_SIZE
                    rank_idx = 7 - (my // SQ_SIZE)
                    clicked_sq = rank_idx * 8 + file_idx
                    clicked_name = sq_name(clicked_sq)

                    if spell_mode and spell_target is None:
                        spell_target = clicked_name
                        selected_sq = None
                        continue

                    if selected_sq is None:
                        if st["board"][clicked_sq] != ".":
                            selected_sq = clicked_sq
                    else:
                        from_str = sq_name(selected_sq)
                        cand_base = f"{from_str}{clicked_name}"
                        full_cmd = f"{prefix}{cand_base}"
                        if f"{full_cmd}q" in st["legal"]:
                            full_cmd = f"{full_cmd}q"
                        if full_cmd in st["legal"]:
                            eng.send(full_cmd)
                            selected_sq, spell_mode, spell_target = None, None, None
                        elif st["board"][clicked_sq] != ".":
                            selected_sq = clicked_sq
                        else:
                            selected_sq = None

        screen.fill((32, 34, 37))
        for r in range(8):
            for f in range(8):
                sq = r * 8 + f
                rect = pygame.Rect(f * SQ_SIZE, (7 - r) * SQ_SIZE, SQ_SIZE, SQ_SIZE)
                pygame.draw.rect(screen, LIGHT_SQ if (r + f) % 2 else DARK_SQ, rect)

                if sq == selected_sq:
                    surf = pygame.Surface((SQ_SIZE, SQ_SIZE), pygame.SRCALPHA)
                    surf.fill(SEL_COLOR)
                    screen.blit(surf, rect.topleft)

                if (st["frozen_mask"] >> sq) & 1:
                    surf = pygame.Surface((SQ_SIZE, SQ_SIZE), pygame.SRCALPHA)
                    surf.fill(FREEZE_OVERLAY)
                    screen.blit(surf, rect.topleft)

                if st["jump_sq"] == sq:
                    pygame.draw.rect(screen, JUMP_RING, rect, 4)

                if sq_name(sq) in legal_dests:
                    surf = pygame.Surface((SQ_SIZE, SQ_SIZE), pygame.SRCALPHA)
                    pygame.draw.circle(surf, LEGAL_DOT, (SQ_SIZE // 2, SQ_SIZE // 2), 13)
                    screen.blit(surf, rect.topleft)

                ch = st["board"][sq]
                if ch in PIECE_LABELS:
                    label, is_white = PIECE_LABELS[ch]
                    bg = (245, 245, 245) if is_white else (28, 28, 32)
                    fg = (25, 25, 28) if is_white else (245, 245, 245)
                    pygame.draw.circle(screen, bg, rect.center, 28)
                    pygame.draw.circle(screen, fg, rect.center, 26, 2)
                    txt = piece_font.render(label, True, fg)
                    screen.blit(txt, txt.get_rect(center=rect.center))

        if game_over:
            overlay = pygame.Surface((BOARD_PX, 110), pygame.SRCALPHA)
            overlay.fill((20, 22, 26, 215))
            screen.blit(overlay, (0, BOARD_PX // 2 - 55))
            if st["status"] in ("checkmate", "king_capture"):
                winner = "Black" if st["turn"] == "w" else "White"
                reason = "KING CAPTURED" if st["status"] == "king_capture" else "CHECKMATE"
                title = f"{reason} — {winner} Wins!"
            else:
                title = "STALEMATE — Draw!"
            t1 = banner_font.render(title, True, (255, 215, 0))
            t2 = ui_font.render("Press [R] to Reset or [U] to Undo", True, (235, 235, 235))
            screen.blit(t1, t1.get_rect(center=(BOARD_PX // 2, BOARD_PX // 2 - 18)))
            screen.blit(t2, t2.get_rect(center=(BOARD_PX // 2, BOARD_PX // 2 + 22)))

        px = BOARD_PX + 16
        lines = [
            f"Turn: {'White' if st['turn'] == 'w' else 'Black'} ({st['status']})",
            f"Bot Auto-Reply [B]: {'ON' if bot_auto else 'OFF'}",
            "",
            f"White Freeze: {st['w_freeze'][0]} (CD {st['w_freeze'][1]})",
            f"White Jump:   {st['w_jump'][0]} (CD {st['w_jump'][1]})",
            f"Black Freeze: {st['b_freeze'][0]} (CD {st['b_freeze'][1]})",
            f"Black Jump:   {st['b_jump'][0]} (CD {st['b_jump'][1]})",
            "",
            f"Spell Mode: {spell_mode or 'None'}",
            f"Spell Target: {spell_target or '-'}",
            "",
            "Hotkeys:",
            "  [F] Toggle Freeze Spell",
            "  [J] Toggle Jump Spell",
            "  [U] Undo   [R] Reset",
            "  [B] Toggle Bot Auto-Play",
        ]
        for i, text in enumerate(lines):
            surf = (ui_font if i < 10 else small_font).render(text, True, (230, 230, 230))
            screen.blit(surf, (px, 18 + i * 28))

        pygame.display.flip()
        clock.tick(60)

    eng.send("quit")
    pygame.quit()


if __name__ == "__main__":
    main()