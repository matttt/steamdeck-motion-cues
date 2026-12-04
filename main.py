from __future__ import annotations

import asyncio
from contextlib import suppress
import json
import math
import os
from pathlib import Path
import pwd
import tempfile
import time
from typing import Any

import decky

BINARY_PATH = os.path.join(os.path.dirname(os.path.realpath(__file__)), "bin", "SteamDeckMotionCues")
MAX_SETTINGS_BYTES = 64 * 1024
DOT_STYLES = ("transparent", "inverted")
MAX_QUICK_FAILURES = 5
STABLE_SECONDS = 10

DEFAULT_SETTINGS: dict[str, Any] = {
    "enabled": False,
    "dotColor": "#ffffff",
    "dotAmount": 4,
    "dotSize": 1.00,
    "transparency": 0.30,
    "response": 1.5,
    "waveMotion": False,
    "simulateMotion": False,
    "dotStyle": "transparent",
}


SETTINGS_NAME = "settings.json"


def _settings_path() -> Path:
    directory = getattr(decky, "DECKY_PLUGIN_SETTINGS_DIR", None) or os.environ["DECKY_PLUGIN_SETTINGS_DIR"]
    return Path(directory) / SETTINGS_NAME


def _read_json(path: Path) -> Any:
    with path.open("rb") as stream:
        data = stream.read(MAX_SETTINGS_BYTES + 1)
    if len(data) > MAX_SETTINGS_BYTES:
        raise ValueError(f"{path} exceeds 64 KiB")
    return json.loads(data)


def _save_settings(settings: dict[str, Any]) -> None:
    path = _settings_path()
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, temporary = tempfile.mkstemp(prefix=".settings-", suffix=".tmp", dir=path.parent)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as stream:
            json.dump(settings, stream, indent=2)
            stream.flush()
            os.fsync(stream.fileno())
        os.chmod(temporary, 0o644)
        os.replace(temporary, path)
    except BaseException:
        with suppress(FileNotFoundError):
            os.unlink(temporary)
        raise


def _read_legacy_settings() -> Any:
    home = getattr(decky, "DECKY_USER_HOME", None) or pwd.getpwuid(os.getuid()).pw_dir
    legacy = Path(home) / ".config" / "MotionCueDots" / "config.json"
    try:
        data = _read_json(legacy)
    except FileNotFoundError:
        return {}
    except (OSError, ValueError, RecursionError) as exc:
        decky.logger.warning("Could not read legacy settings %s: %s", legacy, exc)
        return {}
    decky.logger.info("Migrated settings from %s", legacy)
    return data


def _load_settings() -> dict[str, Any]:
    path = _settings_path()
    try:
        return sanitize_settings(_read_json(path))
    except FileNotFoundError:
        data = _read_legacy_settings()
    except (OSError, ValueError, RecursionError) as exc:
        backup = path.with_name(f"{SETTINGS_NAME}.corrupt-{time.time_ns()}")
        os.replace(path, backup)
        decky.logger.warning("Moved unreadable settings to %s: %s", backup, exc)
        data = {}

    settings = sanitize_settings(data)
    _save_settings(settings)
    return settings


def clamp_number(value: Any, default: float, minimum: float, maximum: float) -> float:
    if isinstance(value, bool):
        return default
    if isinstance(value, int):
        return float(min(max(value, minimum), maximum))
    try:
        numeric = float(value)
    except (TypeError, ValueError, OverflowError):
        return default
    if not math.isfinite(numeric):
        return default
    return min(max(numeric, minimum), maximum)


def normalize_color(value: Any) -> str:
    if not isinstance(value, str):
        return DEFAULT_SETTINGS["dotColor"]

    color = value.strip().lower()
    if not color.startswith("#"):
        color = f"#{color}"
    if len(color) != 7:
        return DEFAULT_SETTINGS["dotColor"]
    try:
        int(color[1:], 16)
    except ValueError:
        return DEFAULT_SETTINGS["dotColor"]
    return color


def sanitize_settings(settings: Any) -> dict[str, Any]:
    if not isinstance(settings, dict):
        settings = {}
    sanitized = DEFAULT_SETTINGS.copy()
    for key in ("enabled", "waveMotion", "simulateMotion"):
        if isinstance(settings.get(key), bool):
            sanitized[key] = settings[key]
    sanitized["dotColor"] = normalize_color(settings.get("dotColor"))
    if settings.get("dotStyle") in DOT_STYLES:
        sanitized["dotStyle"] = settings["dotStyle"]
    sanitized["dotAmount"] = int(
        clamp_number(settings.get("dotAmount"), DEFAULT_SETTINGS["dotAmount"], 2, 24)
    )
    for key, minimum, maximum in (
        ("dotSize", 0.25, 3.0),
        ("transparency", 0.05, 1.0),
        ("response", 0.25, 3.0),
    ):
        sanitized[key] = round(clamp_number(settings.get(key), DEFAULT_SETTINGS[key], minimum, maximum), 3)
    return sanitized


def _renderer_env(user: pwd.struct_passwd) -> dict[str, str]:
    env = {
        "PATH": os.environ.get("PATH", "/usr/local/sbin:/usr/local/bin:/usr/bin"),
        "HOME": user.pw_dir,
        "USER": user.pw_name,
        "LOGNAME": user.pw_name,
        "DISPLAY": ":0",  # Steam uses gamescope's Xwayland on :0.
        "XDG_RUNTIME_DIR": f"/run/user/{user.pw_uid}",
        # No LD_LIBRARY_PATH: the renderer links GLFW statically and uses SteamOS's
        # system libraries, and Decky's own (PyInstaller) library path must not leak in.
    }
    for key in ("LANG", "LC_ALL", "MOTION_CUES_DEBUG"):
        if key in os.environ:
            env[key] = os.environ[key]
    return env


def _renderer_args(settings: dict[str, Any]) -> list[str]:
    color = int(settings["dotColor"][1:], 16)
    red = ((color >> 16) & 0xFF) / 255.0
    green = ((color >> 8) & 0xFF) / 255.0
    blue = (color & 0xFF) / 255.0
    return [
        BINARY_PATH,
        "--dot-amount", str(settings["dotAmount"]),
        "--dot-size", f"{settings['dotSize']:.3f}",
        "--opacity", f"{settings['transparency']:.3f}",
        "--response", f"{settings['response']:.3f}",
        "--color-r", f"{red:.4f}",
        "--color-g", f"{green:.4f}",
        "--color-b", f"{blue:.4f}",
        "--wave", "1" if settings["waveMotion"] else "0",
        "--simulate-motion", "1" if settings["simulateMotion"] else "0",
        "--invert", "1" if settings["dotStyle"] == "inverted" else "0",
    ]


async def _drain_output(stdout: asyncio.StreamReader) -> None:
    # Keep draining even when the renderer prints a line larger than the pipe buffer.
    line = bytearray()
    while chunk := await stdout.read(8192):
        parts = chunk.split(b"\n")
        for index, part in enumerate(parts):
            if index:
                decky.logger.info("[renderer] %s", line.decode(errors="replace").strip())
                line.clear()
            line.extend(part[:2000 - len(line)])
    if line:
        decky.logger.info("[renderer] %s", line.decode(errors="replace").strip())


RESHADE_EFFECT_NAME = "MotionCues.fx"


async def _clear_stale_reshade_effect(env: dict[str, str]) -> None:
    """Remove our gamescope ReShade effect if the renderer died without removing it.

    gamescope keeps the effect (and its last dot positions) when the protocol client
    disconnects, so a killed renderer would leave frozen dots over the game.
    """
    try:
        query = await asyncio.create_subprocess_exec(
            "xprop", "-root", "-notype", "GAMESCOPE_RESHADE_EFFECT",
            env=env, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL,
        )
        output, _ = await asyncio.wait_for(query.communicate(), timeout=2)
        if not output.decode(errors="replace").strip().endswith(f'{RESHADE_EFFECT_NAME}"'):
            return
        remove = await asyncio.create_subprocess_exec(
            "xprop", "-root", "-remove", "GAMESCOPE_RESHADE_EFFECT",
            env=env, stdout=asyncio.subprocess.DEVNULL, stderr=asyncio.subprocess.DEVNULL,
        )
        await asyncio.wait_for(remove.wait(), timeout=2)
        decky.logger.info("Removed the renderer's leftover ReShade effect")
    except Exception as exc:
        decky.logger.warning("Could not check for a leftover ReShade effect: %s", exc)


class Plugin:
    def __init__(self) -> None:
        self.config = DEFAULT_SETTINGS.copy()
        self._settings_loaded = False
        self._game_running = False
        self._closing = False
        self._lock = asyncio.Lock()
        self._proc: asyncio.subprocess.Process | None = None
        self._active_args: list[str] | None = None
        self._drain_task: asyncio.Task[None] | None = None
        self._restart_task: asyncio.Task[None] | None = None
        self._started_at = 0.0
        self._failures = 0
        self._retry_at = 0.0
        self._error: str | None = None

    def _reset_backoff(self) -> None:
        self._failures = 0
        self._retry_at = 0.0

    def _record_failure(self, message: str) -> None:
        self._error = message
        self._failures += 1
        delay = min(2 ** (self._failures - 1), 30)
        self._retry_at = time.monotonic() + delay
        if self._failures >= MAX_QUICK_FAILURES:
            decky.logger.error("%s. Waiting for a settings or game state change", message)
        else:
            decky.logger.error("%s. Retrying in %ss", message, delay)

    async def _start(self, args: list[str]) -> None:
        try:
            # The plugin runs as the desktop user, who already has read/write access to the
            # controller's hidraw nodes through SteamOS's uaccess ACL, so no privilege change.
            user = pwd.getpwuid(os.getuid())
            proc = await asyncio.create_subprocess_exec(
                *args,
                env=_renderer_env(user),
                stdin=asyncio.subprocess.PIPE,
                stdout=asyncio.subprocess.PIPE,
                stderr=asyncio.subprocess.STDOUT,
            )
        except Exception as exc:
            self._record_failure(f"Could not launch renderer: {exc}")
            return

        self._proc = proc
        self._active_args = args
        self._started_at = time.monotonic()
        assert proc.stdout is not None  # Requested PIPE above.
        self._drain_task = asyncio.create_task(_drain_output(proc.stdout))
        decky.logger.info("Started renderer (pid %s)", proc.pid)

    async def _finish_process(self) -> None:
        if self._drain_task is not None:
            try:
                await self._drain_task
            except Exception as exc:
                decky.logger.error("Could not drain renderer output: %s", exc)
        self._drain_task = None
        args = self._active_args or []
        self._proc = None
        self._active_args = None
        if "--invert" in args and args[args.index("--invert") + 1] == "1":
            await _clear_stale_reshade_effect(_renderer_env(pwd.getpwuid(os.getuid())))

    async def _stop(self) -> None:
        proc = self._proc
        if proc is None:
            return
        decky.logger.info("Stopping renderer (pid %s)", proc.pid)
        if proc.stdin is not None:
            proc.stdin.close()
        with suppress(ProcessLookupError):
            proc.terminate()
        try:
            await asyncio.wait_for(proc.wait(), timeout=2)
        except asyncio.TimeoutError:
            with suppress(ProcessLookupError):
                proc.kill()
            await proc.wait()
        await self._finish_process()

    def _cancel_restart(self) -> None:
        if self._restart_task is not None:
            self._restart_task.cancel()
            self._restart_task = None

    async def _restart_after_delay(self) -> None:
        await asyncio.sleep(0.25)
        async with self._lock:
            self._restart_task = None
            await self._reconcile()

    async def _reconcile(self, *, changed: bool = False) -> None:
        # All callers hold _lock across process inspection, stop and start.
        if self._proc is not None:
            if time.monotonic() - self._started_at >= STABLE_SECONDS:
                self._reset_backoff()
                self._error = None
            code = self._proc.returncode
            if code is not None:
                self._cancel_restart()
                await self._finish_process()
                self._record_failure(f"Renderer exited with code {code}")

        if self._closing or not (self.config["enabled"] and self._game_running):
            self._cancel_restart()
            self._reset_backoff()
            self._error = None
            await self._stop()
            return

        if changed:
            self._reset_backoff()
        args = _renderer_args(self.config)
        if self._proc is not None:
            if args == self._active_args:
                self._cancel_restart()
                return
            if changed:
                self._cancel_restart()
                self._restart_task = asyncio.create_task(self._restart_after_delay())
            if self._restart_task is not None:
                return
            await self._stop()

        if self._failures < MAX_QUICK_FAILURES and time.monotonic() >= self._retry_at:
            await self._start(args)

    def _status(self) -> dict[str, bool | str | None]:
        return {
            "running": self._proc is not None and self._proc.returncode is None,
            "gameRunning": self._game_running,
            "enabled": self.config["enabled"],
            "error": self._error,
        }

    async def get_settings(self) -> dict[str, Any]:
        return self.config.copy()

    async def save_settings(self, patch: dict[str, Any]) -> dict[str, Any]:
        if not isinstance(patch, dict):
            raise ValueError("Settings patch must be an object")
        async with self._lock:
            try:
                # Retry a failed load (including quarantine) before replacing its file.
                previous = self.config if self._settings_loaded else _load_settings()
                updated = sanitize_settings({**previous, **patch})
                _save_settings(updated)
            except Exception as exc:
                message = f"Could not save settings: {exc}"
                decky.logger.error(message)
                raise RuntimeError(message) from exc

            changed = self.config != updated
            self.config = updated
            self._settings_loaded = True
            await self._reconcile(changed=changed)
            return self.config.copy()

    async def set_game_running(self, running: bool) -> dict[str, bool | str | None]:
        if not isinstance(running, bool):
            raise ValueError("Game running must be a boolean")
        async with self._lock:
            changed = self._game_running != running
            self._game_running = running
            await self._reconcile(changed=changed)
            return self._status()

    async def get_status(self) -> dict[str, bool | str | None]:
        async with self._lock:
            await self._reconcile()
            return self._status()

    async def _main(self) -> None:
        async with self._lock:
            if not self._settings_loaded:
                try:
                    self.config = _load_settings()
                    self._settings_loaded = True
                except Exception as exc:
                    decky.logger.error("Could not load settings: %s", exc)
        decky.logger.info("Started")
        while not self._closing:
            async with self._lock:
                await self._reconcile()
            await asyncio.sleep(0.25)

    async def _unload(self) -> None:
        async with self._lock:
            self._closing = True
            await self._reconcile()

    async def _uninstall(self) -> None:
        await self._unload()
