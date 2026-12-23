# _*_coding:utf-8_*_
# Author      :ories
# File_Name   :fishing.py
# Create_Date :2026-05-07
# Description :wow fishing script
# IDE         :PyCharm
import json
import random
import sys
import threading
import time
import tkinter as tk
from collections import deque
from pathlib import Path
from tempfile import TemporaryDirectory
from tkinter.scrolledtext import ScrolledText
from typing import NamedTuple

import numpy as np
import Quartz
from AppKit import NSWorkspace
from catap import (
    AudioBuffer,
    AudioProcess,
    AmbiguousAudioProcessError,
    find_process_by_name,
    list_audio_processes,
    record_process,
    record_system_audio,
)

# 改成 True 为测试
DEV = False
TIMEOUT = 120
START_DELAY = 2
KEY_TO_PRESS = '0'
THRESHOLD_DEFAULT = 0.089
SETTINGS_PATH = Path.home() / 'Library' / 'Application Support' / 'AudioDetectionTool' / 'settings.json'
RECENT_PEAK_WINDOW = 12
ENABLE_SYSTEM_AUDIO_FALLBACK = False
TARGET_APP_HINTS = ['Wow', 'World of Warcraft', 'Warcraft', '魔兽世界']
TARGET_AUDIO_HINTS = ['Wow', 'World of Warcraft', 'Warcraft', 'Battle.net', 'wxplayer', '魔兽世界']
KEY_CODE_MAP = {
    'a': 0,
    's': 1,
    'd': 2,
    'f': 3,
    'h': 4,
    'g': 5,
    'z': 6,
    'x': 7,
    'c': 8,
    'v': 9,
    'b': 11,
    'q': 12,
    'w': 13,
    'e': 14,
    'r': 15,
    'y': 16,
    't': 17,
    '1': 18,
    '2': 19,
    '3': 20,
    '4': 21,
    '6': 22,
    '5': 23,
    '9': 25,
    '7': 26,
    '8': 28,
    '0': 29,
    'o': 31,
    'u': 32,
    'i': 34,
    'p': 35,
    'l': 37,
    'j': 38,
    'k': 40,
    'n': 45,
    'm': 46,
    'space': 49,
}


def find_target_pid() -> int:
    apps = NSWorkspace.sharedWorkspace().runningApplications()
    for app in apps:
        name = app.localizedName() or ''
        for hint in TARGET_APP_HINTS:
            if hint.lower() in name.lower():
                pid = int(app.processIdentifier())
                print(f'Using target app: {name} (pid: {pid})')
                return pid

    running_names = sorted(
        {
            (app.localizedName() or '').strip()
            for app in apps
            if (app.localizedName() or '').strip()
        }
    )
    raise RuntimeError(
        'Target app not found.\n'
        f'Expected one of: {", ".join(TARGET_APP_HINTS)}\n'
        'Running applications:\n' + '\n'.join(running_names)
    )


def _find_target_audio_process() -> AudioProcess:
    for hint in TARGET_AUDIO_HINTS:
        try:
            process = find_process_by_name(hint)
        except AmbiguousAudioProcessError as exc:
            print(f'Audio process match is ambiguous for {hint}: {exc}')
            continue

        if process is not None:
            print(
                'Using target audio process: '
                f'{process.name} (pid: {process.pid}, '
                f'audio_id: {process.audio_object_id}, '
                f'bundle: {process.bundle_id or "N/A"})'
            )
            return process

    running_processes = list_audio_processes()
    formatted = [
        f'{process.name} (PID: {process.pid}, Audio ID: {process.audio_object_id}, '
        f'Bundle: {process.bundle_id or "N/A"}, outputting={process.is_outputting})'
        for process in running_processes
    ]
    raise RuntimeError(
        'Target audio process not found.\n'
        f'Expected one of: {", ".join(TARGET_AUDIO_HINTS)}\n'
        'Available audio processes:\n' + '\n'.join(formatted)
    )


def _build_recording_session(on_buffer):
    try:
        process = _find_target_audio_process()
        return record_process(process, on_buffer=on_buffer), f'audio process {process.name}'
    except Exception as exc:
        if not ENABLE_SYSTEM_AUDIO_FALLBACK:
            raise RuntimeError(f'无法捕获目标音频进程：{exc}') from exc
        print(f'{exc}\nFalling back to system audio capture.')
        return record_system_audio(on_buffer=on_buffer), 'system audio'


def normalize_key(key):
    normalized = key.strip().lower()
    if key == ' ' or normalized in {'space', '空格'}:
        return 'space'
    return normalized


class Settings(NamedTuple):
    key: str = KEY_TO_PRESS
    threshold: float = THRESHOLD_DEFAULT


def parse_settings(key, threshold):
    key = normalize_key(key) if isinstance(key, str) else None
    if key not in KEY_CODE_MAP:
        raise ValueError('不支持的快捷键，请输入单个字母、数字或空格')
    try:
        if isinstance(threshold, bool):
            raise ValueError
        value = float(threshold)
        if not 0 <= value <= 1:
            raise ValueError
    except (TypeError, ValueError, OverflowError):
        raise ValueError('阈值必须是 0 到 1 之间的数字') from None
    return Settings(key, value)


def load_settings():
    try:
        data = json.loads(SETTINGS_PATH.read_text(encoding='utf-8'))
        return parse_settings(data['key'], data['threshold'])
    except FileNotFoundError:
        return Settings()
    except (OSError, ValueError, KeyError, TypeError) as exc:
        print(f'无法读取设置，已使用默认值：{exc}')
        return Settings()


def write_settings(settings):
    SETTINGS_PATH.parent.mkdir(parents=True, exist_ok=True)
    # Replace both values together, keeping the previous file if writing fails.
    with TemporaryDirectory(dir=SETTINGS_PATH.parent) as folder:
        temp = Path(folder) / SETTINGS_PATH.name
        temp.write_text(json.dumps(settings._asdict(), indent=2), encoding='utf-8')
        temp.replace(SETTINGS_PATH)


def press_key_to_pid(pid, key=KEY_TO_PRESS):
    key = normalize_key(key)
    keycode = KEY_CODE_MAP.get(key)
    if keycode is None:
        raise ValueError(f'Unsupported key: {key}')

    print(f'Pressing key: {key} -> pid {pid}')
    source = Quartz.CGEventSourceCreate(Quartz.kCGEventSourceStateHIDSystemState)
    key_down = Quartz.CGEventCreateKeyboardEvent(source, keycode, True)
    key_up = Quartz.CGEventCreateKeyboardEvent(source, keycode, False)
    Quartz.CGEventPostToPid(int(pid), key_down)
    Quartz.CGEventPostToPid(int(pid), key_up)


def _buffer_samples(buffer: AudioBuffer) -> np.ndarray:
    fmt = buffer.format
    if fmt.is_float:
        if fmt.bits_per_sample == 32:
            dtype = np.float32
        elif fmt.bits_per_sample == 64:
            dtype = np.float64
        else:
            raise ValueError(f'Unsupported float format: {fmt.bits_per_sample}-bit')
        return np.frombuffer(buffer.data, dtype=dtype).astype(np.float64, copy=False)

    if not fmt.is_signed_integer:
        raise ValueError(
            f'Unsupported sample type: {fmt.sample_type} ({fmt.bits_per_sample}-bit)'
        )

    if fmt.bits_per_sample == 8:
        dtype = np.int8
    elif fmt.bits_per_sample == 16:
        dtype = np.int16
    elif fmt.bits_per_sample == 32:
        dtype = np.int32
    else:
        raise ValueError(f'Unsupported integer format: {fmt.bits_per_sample}-bit')

    samples = np.frombuffer(buffer.data, dtype=dtype).astype(np.float64)
    max_abs = float(1 << (fmt.bits_per_sample - 1))
    return samples / max_abs


def _buffer_volume(buffer: AudioBuffer) -> float:
    samples = _buffer_samples(buffer)
    if samples.size == 0:
        return 0.0
    return float(np.sqrt(np.mean(np.square(samples))))


def listen(stop_event, timeout=TIMEOUT, threshold=THRESHOLD_DEFAULT):
    print(
        'Well, now we are listening for game internal sounds, '
        f'timeout: {timeout} seconds, threshold: {threshold}...'
    )
    history = deque(maxlen=RECENT_PEAK_WINDOW)
    triggered = threading.Event()
    start_time = time.time()

    def on_buffer(buffer: AudioBuffer):
        if stop_event.is_set() or triggered.is_set():
            return

        volume = _buffer_volume(buffer)
        print(f'[{source_label}] Volume: {volume:.4f}')
        history.append(volume)
        recent_peak = max(history)
        print(f'[{source_label}] Recent peak({len(history)}): {recent_peak:.4f}')
        if recent_peak > threshold:
            print('I heard something!')
            triggered.set()

    session, source_label = _build_recording_session(on_buffer)

    try:
        with session:
            while (
                time.time() - start_time < timeout
                and not triggered.is_set()
                and not stop_event.is_set()
            ):
                time.sleep(0.05)
    except Exception as exc:
        print(f'Audio device error: {exc}')
        raise

    if stop_event.is_set():
        print('Stopped listening.')
        return None

    if not triggered.is_set():
        print(f'I do not hear anything already {timeout} seconds!')
    return triggered.is_set()


class TextRedirector:
    def __init__(self, app, stream, tag='log'):
        self.app = app
        self.stream = stream
        self.tag = tag

    def write(self, text):
        if self.stream:
            self.stream.write(text)
            self.stream.flush()
        self.app.append_log(text)

    def flush(self):
        if self.stream:
            self.stream.flush()


class FishingApp:
    def __init__(self):
        self.root = tk.Tk()
        self.root.title('钓鱼')
        self.root.geometry('500x340')
        self.root.minsize(500, 340)
        self.root.resizable(True, True)

        self.stop_event = threading.Event()
        self.worker = None
        self.status_var = tk.StringVar(value='未启动')
        self.settings = load_settings()
        self.threshold_var = tk.StringVar(value=str(self.settings.threshold))
        self.key_var = tk.StringVar(value=self.settings.key)

        button_frame = tk.Frame(self.root)
        button_frame.pack(pady=20)

        self.start_button = tk.Button(button_frame, text='启动', width=10, command=self.start)
        self.start_button.pack(side=tk.LEFT, padx=10)

        self.stop_button = tk.Button(button_frame, text='停止', width=10, command=self.stop, state=tk.DISABLED)
        self.stop_button.pack(side=tk.LEFT, padx=10)

        tk.Label(self.root, textvariable=self.status_var).pack(pady=5)
        settings_frame = tk.Frame(self.root)
        settings_frame.pack(pady=2)

        tk.Label(settings_frame, text='快捷键').grid(row=0, column=0, padx=4)
        tk.Entry(settings_frame, textvariable=self.key_var, width=6).grid(row=0, column=1, padx=4)
        tk.Label(settings_frame, text='阈值 (0~1)').grid(row=0, column=2, padx=4)
        tk.Entry(settings_frame, textvariable=self.threshold_var, width=8).grid(row=0, column=3, padx=4)
        self.save_button = tk.Button(settings_frame, text='保存', command=self.save_settings)
        self.save_button.grid(row=0, column=4, padx=4)
        self.reset_button = tk.Button(settings_frame, text='恢复默认', command=self.reset_settings)
        self.reset_button.grid(row=0, column=5, padx=4)
        self.settings_note = tk.StringVar(value='快捷键支持单个字母、数字或空格 (space)')
        tk.Label(self.root, textvariable=self.settings_note, wraplength=470).pack(pady=3)
        for var in (self.key_var, self.threshold_var):
            var.trace_add('write', lambda *_: self.settings_note.set('修改后点击保存，下次打开时自动加载'))

        self.log_text = ScrolledText(self.root, width=56, height=7, wrap=tk.WORD)
        self.log_text.pack(side=tk.BOTTOM, pady=8)
        self.log_text.configure(state=tk.DISABLED)

        self.stdout_redirector = TextRedirector(self, sys.stdout)
        self.stderr_redirector = TextRedirector(self, sys.stderr, tag='error')
        sys.stdout = self.stdout_redirector
        sys.stderr = self.stderr_redirector

        self.root.protocol('WM_DELETE_WINDOW', self.close)

    def append_log(self, text):
        if not text:
            return

        def update():
            try:
                self.log_text.configure(state=tk.NORMAL)
                self.log_text.insert(tk.END, text)
                self.log_text.see(tk.END)
                self.log_text.configure(state=tk.DISABLED)
            except tk.TclError:
                pass

        try:
            self.root.after(0, update)
        except tk.TclError:
            pass

    def set_status(self, text):
        print(text)
        try:
            self.root.after(0, lambda: self.status_var.set(text))
        except tk.TclError:
            pass

    def set_running_ui(self, running):
        def update():
            self.start_button.config(state=tk.DISABLED if running else tk.NORMAL)
            self.stop_button.config(state=tk.NORMAL if running else tk.DISABLED)

        try:
            self.root.after(0, update)
        except tk.TclError:
            pass

    def sleep_interruptible(self, seconds):
        end_time = time.time() + seconds
        while time.time() < end_time:
            if self.stop_event.is_set():
                return True
            time.sleep(min(0.1, end_time - time.time()))
        return self.stop_event.is_set()

    def read_inputs(self):
        return parse_settings(self.key_var.get(), self.threshold_var.get())

    def reset_settings(self):
        self.key_var.set(KEY_TO_PRESS)
        self.threshold_var.set(str(THRESHOLD_DEFAULT))
        self.settings_note.set('已恢复默认值，点击保存后下次打开仍使用默认值')

    def save_settings(self):
        try:
            settings = self.read_inputs()
            write_settings(settings)
        except (ValueError, OSError) as exc:
            self.settings_note.set(f'保存失败：{exc}')
            return
        self.settings = settings
        self.key_var.set(settings.key)
        self.threshold_var.set(str(settings.threshold))
        self.settings_note.set(f'已保存快捷键 {settings.key}，阈值 {settings.threshold}')

    def start(self):
        if self.worker and self.worker.is_alive():
            return

        try:
            self.settings = self.read_inputs()
        except ValueError as exc:
            self.set_status(f'错误：{exc}')
            return

        self.stop_event.clear()
        self.set_running_ui(True)
        self.worker = threading.Thread(target=self.run_script, daemon=True)
        self.worker.start()

    def stop(self):
        self.set_status('正在停止...')
        self.stop_event.set()

    def run_script(self):
        try:
            target_pid = find_target_pid()
            self.set_status(f'目标进程 PID: {target_pid}')
            self.set_status(f'启动后等待 {START_DELAY} 秒...')
            if self.sleep_interruptible(START_DELAY):
                return

            press_key_to_pid(target_pid, self.settings.key)

            while not self.stop_event.is_set():
                threshold = self.settings.threshold
                self.set_status(f'监听中，最长 {TIMEOUT} 秒，阈值 {threshold:.4f}...')
                result = listen(self.stop_event, threshold=threshold)

                if result is None or self.stop_event.is_set():
                    break

                if result:
                    self.set_status(f'检测到声音，按 {self.settings.key}')
                    press_key_to_pid(target_pid, self.settings.key)
                    sleep_time = random.uniform(1, 3)
                    self.set_status(f'等待 {sleep_time:.2f} 秒后再次按 {self.settings.key}')
                    if self.sleep_interruptible(sleep_time):
                        break
                    press_key_to_pid(target_pid, self.settings.key)
                else:
                    self.set_status(f'{TIMEOUT} 秒未检测到声音，重复按 {self.settings.key}')
                    press_key_to_pid(target_pid, self.settings.key)
        except Exception as exc:
            self.set_status(f'错误：{exc}')
        finally:
            self.stop_event.set()
            self.set_running_ui(False)
            if self.status_var.get() == '正在停止...':
                self.set_status('已停止')

    def close(self):
        self.stop_event.set()
        sys.stdout = self.stdout_redirector.stream
        sys.stderr = self.stderr_redirector.stream
        self.root.destroy()

    def run(self):
        self.root.mainloop()


if __name__ == '__main__':
    FishingApp().run()
