"""The session this replay was recorded from, on the 32-bit build:

    python tools/pc/replay.py record tests/pc/replays/mod-ai-levels
        --session tests/pc/replays/mod-ai-levels/session.py --mods tests/pc/replays/mod-ai-levels/mods.py --hash-every 4

A duel against Simon Muran, whom a mod gave a level, and one against Jono, whom it did not: AI Hard Mode, on for that mod and
not by the player, plans the first and leaves the second to the disc's AI. A play has to know which it was from the recording
(`mod.ai-hard-mode.on_for_others=1`), as it turns the mod on itself. Kept to record it again; playing does not run it."""

DECK = "1-40"


def run(game, out):
    for opponent in (1, 3):
        game.goto("duel", opponent=opponent, deck=DECK)
        game.duel_ready()
        for turn in range(3):
            if game.duel_over():
                break
            game.play_card(turn)
            if not game.duel_over():
                game.end_turn()
    game.step(60)
