"""A small headless libretro front end (ctypes): load a core, run frames with a pad mask, read RAM, save and restore a state, set cheats.

Used by cheat_audit.py. No video or audio is kept; the frame size and a hash of the last picture are enough to see that a
game is still drawing."""
import ctypes
import hashlib
import os

RETRO_ENV_GET_SYSTEM_DIRECTORY = 9
RETRO_ENV_SET_PIXEL_FORMAT = 10
RETRO_ENV_GET_VARIABLE = 15
RETRO_ENV_SET_VARIABLES = 16
RETRO_ENV_GET_VARIABLE_UPDATE = 17
RETRO_ENV_GET_LOG_INTERFACE = 27
RETRO_ENV_GET_SAVE_DIRECTORY = 31
RETRO_ENV_GET_CORE_ASSETS_DIRECTORY = 30
RETRO_ENV_GET_LANGUAGE = 39
RETRO_ENV_GET_CORE_OPTIONS_VERSION = 52
RETRO_MEMORY_SYSTEM_RAM = 2

ENV_CB = ctypes.CFUNCTYPE(ctypes.c_bool, ctypes.c_uint, ctypes.c_void_p)
VIDEO_CB = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_uint, ctypes.c_uint, ctypes.c_size_t)
AUDIO_CB = ctypes.CFUNCTYPE(None, ctypes.c_int16, ctypes.c_int16)
BATCH_CB = ctypes.CFUNCTYPE(ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t)
POLL_CB = ctypes.CFUNCTYPE(None)
INPUT_CB = ctypes.CFUNCTYPE(ctypes.c_int16, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint)
LOG_CB = ctypes.CFUNCTYPE(None, ctypes.c_int, ctypes.c_char_p)


class Variable(ctypes.Structure):
    _fields_ = [('key', ctypes.c_char_p), ('value', ctypes.c_char_p)]


class GameInfo(ctypes.Structure):
    _fields_ = [('path', ctypes.c_char_p), ('data', ctypes.c_void_p), ('size', ctypes.c_size_t), ('meta', ctypes.c_char_p)]


class Core:
    def __init__(self, core_path, system_dir, options):
        self.lib = ctypes.CDLL(os.path.abspath(core_path))
        self.options = {k.encode(): v.encode() for k, v in options.items()}
        self.system_dir = os.path.abspath(system_dir).encode()
        self.mask = 0
        self.width = self.height = 0
        self.picture = b''
        self.pixfmt = 0
        self.pitch = 0
        self.frames = 0
        self._keep = []
        self.env = ENV_CB(self._environment)
        self.video = VIDEO_CB(self._video)
        self.audio = AUDIO_CB(lambda l, r: None)
        self.batch = BATCH_CB(lambda data, n: n)
        self.poll = POLL_CB(lambda: None)
        self.input = INPUT_CB(self._input)
        self.log = LOG_CB(lambda level, text: None)
        lib = self.lib
        lib.retro_get_memory_data.restype = ctypes.c_void_p
        lib.retro_get_memory_size.restype = ctypes.c_size_t
        lib.retro_serialize_size.restype = ctypes.c_size_t
        lib.retro_serialize.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        lib.retro_unserialize.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        lib.retro_cheat_set.argtypes = [ctypes.c_uint, ctypes.c_bool, ctypes.c_char_p]
        lib.retro_set_environment(self.env)
        lib.retro_init()
        lib.retro_set_video_refresh(self.video)
        lib.retro_set_audio_sample(self.audio)
        lib.retro_set_audio_sample_batch(self.batch)
        lib.retro_set_input_poll(self.poll)
        lib.retro_set_input_state(self.input)

    def _environment(self, cmd, data):
        if cmd == RETRO_ENV_GET_SYSTEM_DIRECTORY or cmd == RETRO_ENV_GET_SAVE_DIRECTORY or cmd == RETRO_ENV_GET_CORE_ASSETS_DIRECTORY:
            ctypes.cast(data, ctypes.POINTER(ctypes.c_char_p))[0] = self.system_dir
            return True
        if cmd == RETRO_ENV_SET_PIXEL_FORMAT:
            self.pixfmt = ctypes.cast(data, ctypes.POINTER(ctypes.c_int))[0]
            return True
        if cmd == RETRO_ENV_GET_VARIABLE:
            var = ctypes.cast(data, ctypes.POINTER(Variable))[0]
            value = self.options.get(var.key)
            if value is None:
                return False
            var.value = value
            return True
        if cmd == RETRO_ENV_GET_VARIABLE_UPDATE:
            ctypes.cast(data, ctypes.POINTER(ctypes.c_bool))[0] = False
            return True
        if cmd == RETRO_ENV_SET_VARIABLES:
            return True
        if cmd == RETRO_ENV_GET_LOG_INTERFACE:
            ctypes.cast(data, ctypes.POINTER(ctypes.c_void_p))[0] = ctypes.cast(self.log, ctypes.c_void_p)
            return True
        if cmd == RETRO_ENV_GET_CORE_OPTIONS_VERSION:
            ctypes.cast(data, ctypes.POINTER(ctypes.c_uint))[0] = 0
            return True
        return False

    def _video(self, data, w, h, pitch):
        self.width, self.height, self.pitch = w, h, pitch
        if data:
            self.picture = ctypes.string_at(data, min(pitch * h, 1 << 21))

    def _input(self, port, device, index, ident):
        if port or device != 1:
            return 0
        if ident == 256:
            return self.mask
        return (self.mask >> ident) & 1 if ident < 16 else 0

    def load(self, path):
        info = GameInfo(path.encode(), None, 0, None)
        self._keep.append(info)
        if not self.lib.retro_load_game(ctypes.byref(info)):
            raise RuntimeError('core refused the game')

    def run(self, frames, schedule=None):
        for _ in range(frames):
            self.mask = schedule(self.frames) if schedule else self.mask
            self.lib.retro_run()
            self.frames += 1

    def ram(self):
        base = self.lib.retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM)
        size = self.lib.retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) or 0x200000
        return (ctypes.c_ubyte * size).from_address(base)

    def save(self):
        size = self.lib.retro_serialize_size()
        buf = ctypes.create_string_buffer(size)
        if not self.lib.retro_serialize(buf, size):
            raise RuntimeError('serialize failed')
        return buf.raw, self.frames

    def restore(self, state):
        raw, frames = state
        if not self.lib.retro_unserialize(raw, len(raw)):
            raise RuntimeError('unserialize failed')
        self.frames = frames

    def cheats(self, codes):
        self.lib.retro_cheat_reset()
        for i, code in enumerate(codes):
            self.lib.retro_cheat_set(i, True, code.encode())

    def picture_hash(self):
        return hashlib.sha1(self.picture).hexdigest()[:12]

    def ppm(self, path):
        """write the last picture as a PPM (0RGB1555, XRGB8888 or RGB565 as the core said)"""
        w, h, p, d = self.width, self.height, self.pitch, self.picture
        rows = bytearray()
        for y in range(h):
            row = d[y * p:y * p + (w * (4 if self.pixfmt == 1 else 2))]
            if self.pixfmt == 1:
                for x in range(w):
                    rows += bytes((row[x * 4 + 2], row[x * 4 + 1], row[x * 4]))
            else:
                for x in range(w):
                    v = row[x * 2] | (row[x * 2 + 1] << 8)
                    if self.pixfmt == 2:
                        rows += bytes(((v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31))
                    else:
                        rows += bytes((((v >> 10) & 31) * 255 // 31, ((v >> 5) & 31) * 255 // 31, (v & 31) * 255 // 31))
        with open(path, 'wb') as f:
            f.write(b'P6 %d %d 255\n' % (w, h) + bytes(rows))
