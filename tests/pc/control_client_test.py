"""yfm_control.Game.command against a made-up game (CTest pc_control_client): no game needed.

A game that is slow to answer is waited for, not taken for one that closed
its channel; a channel the game closes says whether the game still runs
or how it ended, and ends with its log's last lines (none, or the end of
a long one); a game that does not answer in command_timeout is ended
(GameHung). notes/agent-control.md, "Transport". A phone's restart
(follow_restart(reconnect_only=True)) is followed by connecting again once
the old game let go and the new one listens on the port, and one that never
lets go is said not to have been seen."""
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/pc"))
import yfm_control  # noqa: E402


def made_up_game(work: Path, serve, command_timeout: float = 5.0, exit_code: int | None = None) -> yfm_control.Game:
    """A Game whose process is a sleeping Python (or one that has ended with
    exit_code) and whose channel is served by serve(connection) on a thread."""
    listener = socket.create_server(("127.0.0.1", 0))
    port = listener.getsockname()[1]

    def accept() -> None:
        connection, _ = listener.accept()
        listener.close()
        try:
            serve(connection)
        finally:
            connection.close()

    threading.Thread(target=accept, daemon=True).start()
    game = object.__new__(yfm_control.Game)
    game.command_timeout = command_timeout
    game._hung = ""
    game._buffer = b""
    game.frame = game.vblank = 0
    game.log_path = work / "game.log"
    game.log_path.write_text("memories-pc: control: the client took none of a reply for a second (3 bytes left); "
                             "it is dropped\n")
    if exit_code is None:
        game.process = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
    else:
        game.process = subprocess.Popen([sys.executable, "-c", f"raise SystemExit({exit_code})"])
        game.process.wait()
    game.connection = socket.create_connection(("127.0.0.1", port), timeout=5)
    game.connection.settimeout(command_timeout)
    return game


def read_line(connection: socket.socket) -> bytes:
    data = b""
    while not data.endswith(b"\n"):
        chunk = connection.recv(1)
        if not chunk:
            break
        data += chunk
    return data


def main() -> None:
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)

        # Slow, not gone: the reply comes 2 s late, in pieces.
        def slow(connection: socket.socket) -> None:
            assert read_line(connection) == b"info\n"
            time.sleep(2)
            connection.sendall(b"ok frame 5 ")
            time.sleep(0.2)
            connection.sendall(b"vblank 9\n")

        game = made_up_game(work, slow)
        started = time.monotonic()
        assert game.command("info") == "frame 5 vblank 9"
        assert time.monotonic() - started >= 1.9
        assert game.process.poll() is None
        game.process.kill()
        game.process.wait()

        # Closed by a game that runs on: the error says so, with the log.
        def drop(connection: socket.socket) -> None:
            read_line(connection)

        game = made_up_game(work, drop)
        try:
            game.command("step 1")
        except yfm_control.ControlError as error:
            text = str(error)
            assert text.startswith("the game closed the channel after 'step 1' (the game still runs)"), text
            assert "took none of a reply for a second" in text, text
        else:
            raise AssertionError("no ControlError for a closed channel")
        game.process.kill()
        game.process.wait()

        # Closed by a game that has ended: the error says how.
        game = made_up_game(work, drop, exit_code=3)
        try:
            game.command("step 1")
        except yfm_control.ControlError as error:
            assert str(error).startswith("the game closed the channel after 'step 1' (the game ended with 3)"), error
        else:
            raise AssertionError("no ControlError for a closed channel")

        # The log's end: a log that is not there, and one past the 64 KiB read.
        game.log_path = work / "missing.log"
        assert game._log_tail().startswith("(unreadable: "), game._log_tail()
        game.log_path = work / "long.log"
        game.log_path.write_bytes(b"".join(b"line %d\n" % number for number in range(20000)))   # about 190 KiB
        assert game.log_path.stat().st_size > 0x10000
        assert game._log_tail(3) == "line 19997\nline 19998\nline 19999\n", game._log_tail(3)

        # No reply in command_timeout: a hung game, which is ended.
        def silent(connection: socket.socket) -> None:
            read_line(connection)
            time.sleep(3)

        game = made_up_game(work, silent, command_timeout=0.5)
        try:
            game.command("step 1")
        except yfm_control.GameHung:
            pass
        else:
            raise AssertionError("no GameHung past command_timeout")
        assert game.process.poll() is not None

        # A restart on a phone (follow_restart(reconnect_only=True)): the old game lets the client go, nothing listens for
        # a moment, then the new game listens on the same port and answers. No process is looked at.
        reconnected = reconnect_case()
        # A game that never lets the client go: the restart was not seen.
        not_seen = not_seen_case()
    print("control client: a slow reply is waited for; a closed channel (game running or ended), "
          "the log's end and a hung game are told apart; a phone's restart is followed by connecting again "
          f"({reconnected}), and one never seen is said ({not_seen})")


def listen(port: int = 0) -> socket.socket:
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", port))
    listener.listen(4)
    return listener


def attached(port: int, command_timeout: float = 5.0) -> yfm_control.Game:
    """A Game attached to a game it did not start (remote.py's way on a phone): no process."""
    game = object.__new__(yfm_control.Game)
    game.command_timeout = command_timeout
    game._hung = ""
    game._buffer = b""
    game.frame = game.vblank = 0
    game.process = None
    game.port = port
    game.connection = socket.create_connection(("127.0.0.1", port), timeout=5)
    game.connection.settimeout(command_timeout)
    return game


def reconnect_case() -> str:
    old = listen()
    port = old.getsockname()[1]

    def games() -> None:
        connection, _ = old.accept()
        old.close()
        time.sleep(0.3)
        connection.close()   # the old game ends
        time.sleep(1.0)      # nothing listens: connects are refused
        new = listen(port)
        connection, _ = new.accept()
        new.close()
        for _ in range(2):   # the probe's info and follow_restart's own
            assert read_line(connection) == b"info\n"
            connection.sendall(b"ok frame 1 vblank 2 mode 0 build 1 jumps 0 clock virtual replay none\n")
        read_line(connection)
        connection.close()

    thread = threading.Thread(target=games, daemon=True)
    thread.start()
    game = attached(port)
    started = time.monotonic()
    info = game.follow_restart(20.0, reconnect_only=True)
    took = time.monotonic() - started
    assert info["frame"] == 1 and info["vblank"] == 2, info
    assert took >= 1.0, took
    game.connection.close()
    thread.join(5)
    return f"{took:.1f} s"


def not_seen_case() -> str:
    listener = listen()
    port = listener.getsockname()[1]
    held = []

    def game_that_stays() -> None:
        connection, _ = listener.accept()
        held.append(connection)   # never closed until the test is done

    threading.Thread(target=game_that_stays, daemon=True).start()
    game = attached(port)
    try:
        game.follow_restart(1.0, reconnect_only=True)
    except yfm_control.ControlError as error:
        assert "the restart was not seen" in str(error), error
    else:
        raise AssertionError("a restart that never came was followed")
    finally:
        for connection in held:
            connection.close()
        listener.close()
    return "said"


if __name__ == "__main__":
    main()
