# libcdbc — Compiled DBC for CAN signal decoding.
# Copyright (c) 2026 Race-AI. MIT License. See LICENSE file.

"""
libcdbc Python bindings via ctypes.
Zero build dependency — loads the shared library directly.

Usage:
    import cdbc
    cdbc.init("data/signals.json")

    schema = cdbc.Schema("path/to/file.cdbc")
    decoder = cdbc.Decoder(schema)
    signals = decoder.decode(0x321, bytes.fromhex("E0 2E 58 1B 7B 00 01 00"))
    for s in signals:
        print(f"{s.display_name} = {s.physical_value}")
"""

import ctypes
import ctypes.util
import os
from pathlib import Path

# ── Find and load the shared library ───────────────────────────────────

def _find_lib():
    env = os.environ.get("LIBCDBC_PATH")
    if env and os.path.isfile(env):
        return env
    here = Path(__file__).parent
    for name in ("libcdbc.dylib", "libcdbc.so", "cdbc.dll"):
        p = here / name
        if p.exists():
            return str(p)
    build = here.parent.parent / "build"
    for name in ("libcdbc.dylib", "libcdbc.so"):
        p = build / name
        if p.exists():
            return str(p)
    path = ctypes.util.find_library("cdbc")
    if path:
        return path
    raise RuntimeError("Cannot find libcdbc. Set LIBCDBC_PATH or build with cmake.")

_lib = ctypes.CDLL(_find_lib())

# ── C struct definitions ───────────────────────────────────────────────

class _Bitfield(ctypes.Structure):
    _fields_ = [("start_bit", ctypes.c_uint16), ("bit_length", ctypes.c_uint16),
                ("byte_order", ctypes.c_uint8)]

class _Composite(ctypes.Structure):
    _fields_ = [("present", ctypes.c_bool), ("sign_bit", _Bitfield),
                ("negate_when", ctypes.c_int)]

class _ValueEntry(ctypes.Structure):
    _fields_ = [("raw_value", ctypes.c_int32), ("label", ctypes.c_char_p)]

class _Signal(ctypes.Structure):
    _fields_ = [
        ("seq", ctypes.c_uint32), ("signal_id", ctypes.c_uint16),
        ("display_name", ctypes.c_char_p), ("original_name", ctypes.c_char_p),
        ("start_bit", ctypes.c_uint16), ("bit_length", ctypes.c_uint16),
        ("byte_order", ctypes.c_uint8), ("is_signed", ctypes.c_bool),
        ("factor", ctypes.c_double), ("offset", ctypes.c_double),
        ("unit", ctypes.c_char_p), ("composite", _Composite),
        ("value_table", ctypes.POINTER(_ValueEntry)), ("value_table_count", ctypes.c_uint16),
    ]

class _Decoded(ctypes.Structure):
    _fields_ = [
        ("seq", ctypes.c_uint32), ("signal_id", ctypes.c_uint16),
        ("display_name", ctypes.c_char_p), ("raw_value", ctypes.c_int64),
        ("physical_value", ctypes.c_double), ("label", ctypes.c_char_p),
    ]


# ── Function signatures ────────────────────────────────────────────────

_u8p = ctypes.POINTER(ctypes.c_uint8)
_vp = ctypes.c_void_p
_cp = ctypes.c_char_p
_sz = ctypes.c_size_t
_b = ctypes.c_bool
_i = ctypes.c_int
_u16 = ctypes.c_uint16
_u32 = ctypes.c_uint32
_u64 = ctypes.c_uint64
_i64 = ctypes.c_int64

def _sig(fn, ret, args):
    fn.restype = ret
    fn.argtypes = args

# Schema I/O
_sig(_lib.cdbc_schema_load, _vp, [_cp, _b])
_sig(_lib.cdbc_schema_load_from_buffer, _vp, [_u8p, _sz, _b])
_sig(_lib.cdbc_schema_save, _i, [_vp, _cp])
_sig(_lib.cdbc_schema_embed, None, [_vp, _cp, _sz, _cp, _sz])
_sig(_lib.cdbc_schema_free, None, [_vp])
_sig(_lib.cdbc_schema_embedded_dbc_ptr, _cp, [_vp, ctypes.POINTER(_sz)])
_sig(_lib.cdbc_schema_embedded_map_ptr, _cp, [_vp, ctypes.POINTER(_sz)])
# Decoder
_sig(_lib.cdbc_decoder_create, _vp, [_vp])
_sig(_lib.cdbc_decoder_free, None, [_vp])
_sig(_lib.cdbc_decoder_reset, None, [_vp])
_sig(_lib.cdbc_decode, _i, [_vp, _u32, _u8p, _sz, ctypes.POINTER(_Decoded), _i])

# Init / shutdown
_sig(_lib.cdbc_init, _i, [_cp])
_sig(_lib.cdbc_init_from_buffer, _i, [_cp, _sz])
_sig(_lib.cdbc_shutdown, None, [])

# Lookups
_sig(_lib.cdbc_signal_name_ptr, _cp, [_u16])

# Mapping object
_sig(_lib.cdbc_mapping_load, _vp, [_cp])
_sig(_lib.cdbc_mapping_load_from_buffer, _vp, [_cp, _sz])
_sig(_lib.cdbc_mapping_free, None, [_vp])
_sig(_lib.cdbc_mapping_resolve, _u16, [_vp, _cp])

# DBC parser
_sig(_lib.cdbc_dbc_create_from_buffer, _vp, [_cp, _sz, _cp])
_sig(_lib.cdbc_dbc_load, _vp, [_cp, _cp])
_sig(_lib.cdbc_dbc_free, None, [_vp])

# Adapter
_sig(_lib.cdbc_raw_messages_create, _vp, [_vp, ctypes.POINTER(_u16)])
_sig(_lib.cdbc_raw_messages_free, None, [_vp, _u16])
_sig(_lib.cdbc_mappings_create, _vp, [_vp, _vp, ctypes.POINTER(_u16)])
_sig(_lib.cdbc_mappings_free, None, [_vp, _u16])
_sig(_lib.cdbc_composites_create, _vp, [_vp, _vp, ctypes.POINTER(_u16)])
_sig(_lib.cdbc_composites_free, None, [_vp, _u16])

# Bit extraction
_sig(_lib.cdbc_extract_intel, _u64, [_u8p, _sz, _i, _i])
_sig(_lib.cdbc_extract_motorola, _u64, [_u8p, _sz, _i, _i])
_sig(_lib.cdbc_extract, _u64, [_u8p, _sz, ctypes.POINTER(_Bitfield)])
_sig(_lib.cdbc_extract_signed, _i64, [_u8p, _sz, _i, _i, ctypes.c_uint8, _b])

# SHA-256
_sig(_lib.cdbc_sha256, None, [_u8p, _sz, ctypes.c_uint8 * 32])

# ── Public API ─────────────────────────────────────────────────────────

SIG_NONE = 0xFFFF

# Init / shutdown
def init(signals_path: str):
    if _lib.cdbc_init(signals_path.encode()) != 0:
        raise RuntimeError(f"cdbc_init failed: {signals_path}")

def init_from_buffer(sig_text: str):
    s = sig_text.encode()
    if _lib.cdbc_init_from_buffer(s, len(s)) != 0:
        raise RuntimeError("cdbc_init_from_buffer failed")

def shutdown():
    _lib.cdbc_shutdown()

# Lookups
def signal_name(signal_id: int) -> str | None:
    r = _lib.cdbc_signal_name_ptr(signal_id)
    return r.decode() if r else None


class Mapping:
    """Per-car signal mapping. Requires init() first."""
    def __init__(self, *, path: str = None, text: str = None):
        if path:
            self._ptr = _lib.cdbc_mapping_load(path.encode())
        elif text is not None:
            b = text.encode()
            self._ptr = _lib.cdbc_mapping_load_from_buffer(b, len(b))
        else:
            raise ValueError("Provide path or text")
        if not self._ptr:
            raise ValueError(f"Failed to load mapping: {path or '(buffer)'}")

    def __del__(self):
        if hasattr(self, "_ptr") and self._ptr:
            _lib.cdbc_mapping_free(self._ptr)
            self._ptr = None

    def resolve(self, vendor_name: str) -> int:
        return _lib.cdbc_mapping_resolve(self._ptr, vendor_name.encode())

# SHA-256
def sha256(data: bytes) -> bytes:
    buf = (ctypes.c_uint8 * len(data))(*data)
    out = (ctypes.c_uint8 * 32)()
    _lib.cdbc_sha256(buf, len(data), out)
    return bytes(out)

# Bit extraction
def extract_intel(data: bytes, start_bit: int, bit_length: int) -> int:
    buf = (ctypes.c_uint8 * len(data))(*data)
    return _lib.cdbc_extract_intel(buf, len(data), start_bit, bit_length)

def extract_motorola(data: bytes, start_bit: int, bit_length: int) -> int:
    buf = (ctypes.c_uint8 * len(data))(*data)
    return _lib.cdbc_extract_motorola(buf, len(data), start_bit, bit_length)

def extract_signed(data: bytes, start_bit: int, bit_length: int,
                   byte_order: int, is_signed: bool) -> int:
    buf = (ctypes.c_uint8 * len(data))(*data)
    return _lib.cdbc_extract_signed(buf, len(data), start_bit, bit_length,
                                     byte_order, is_signed)

# ── Classes ────────────────────────────────────────────────────────────

class DecodedSignal:
    __slots__ = ("seq", "signal_id", "display_name", "raw_value",
                 "physical_value", "label")

    def __init__(self, d: _Decoded):
        self.seq = d.seq
        self.signal_id = d.signal_id
        self.display_name = d.display_name.decode() if d.display_name else ""
        self.raw_value = d.raw_value
        self.physical_value = d.physical_value
        self.label = d.label.decode() if d.label else None

    @property
    def raw_bits(self) -> int:
        """Exact bit pattern for unsigned 64-bit fields."""
        return self.raw_value & ((1 << 64) - 1)

    def __repr__(self):
        return f"<Signal {self.display_name}={self.physical_value:.4f}>"


class Schema:
    """Loaded .cdbc schema. Owns the C pointer."""
    def __init__(self, path: str = None, *, data: bytes = None, verify_hash: bool = True):
        if path:
            self._ptr = _lib.cdbc_schema_load(path.encode(), verify_hash)
        elif data is not None:
            buf = (ctypes.c_uint8 * len(data))(*data)
            self._ptr = _lib.cdbc_schema_load_from_buffer(buf, len(data), verify_hash)
        else:
            raise ValueError("Provide path or data")
        if not self._ptr:
            raise ValueError(f"Failed to read schema: {path or '(buffer)'}")

    def __del__(self):
        if hasattr(self, "_ptr") and self._ptr:
            _lib.cdbc_schema_free(self._ptr)
            self._ptr = None

    def write(self, path: str) -> int:
        return _lib.cdbc_schema_save(self._ptr, path.encode())

    def embed(self, dbc_source: str | None = None, map_json: str | None = None):
        """Embed or replace the DBC source and mapping JSON. Pass None to clear."""
        dbc = dbc_source.encode() if dbc_source else None
        mp = map_json.encode() if map_json else None
        _lib.cdbc_schema_embed(self._ptr,
            dbc, len(dbc) if dbc else 0,
            mp, len(mp) if mp else 0)

    @property
    def embedded_dbc_source(self) -> str | None:
        """Original DBC source text, if embedded with --embed-source."""
        sz = _sz()
        p = _lib.cdbc_schema_embedded_dbc_ptr(self._ptr, ctypes.byref(sz))
        return p.decode() if p else None

    @property
    def embedded_map_json(self) -> str | None:
        """Mapping JSON, if embedded with --embed-source."""
        sz = _sz()
        p = _lib.cdbc_schema_embedded_map_ptr(self._ptr, ctypes.byref(sz))
        return p.decode() if p else None


class _OwnedCArray:
    """Opaque C array handle with automatic cleanup."""
    def __init__(self, ptr, count: int, free_fn):
        self.ptr = ptr
        self.count = count
        self._free_fn = free_fn

    def __del__(self):
        if self.ptr:
            self._free_fn(self.ptr, self.count)
            self.ptr = None


class DBCDatabase:
    """Parsed .dbc file. Owns the C pointer."""
    def __init__(self, *, path: str = None, text: str = None, name: str = "Untitled"):
        if path:
            self._ptr = _lib.cdbc_dbc_load(path.encode(), name.encode())
        elif text is not None:
            b = text.encode()
            self._ptr = _lib.cdbc_dbc_create_from_buffer(b, len(b), name.encode())
        else:
            raise ValueError("Provide path or text")
        if not self._ptr:
            raise ValueError(f"Failed to parse DBC: {name}")

    def __del__(self):
        if hasattr(self, "_ptr") and self._ptr:
            _lib.cdbc_dbc_free(self._ptr)
            self._ptr = None

    def suggest_mappings(self, mapping: Mapping) -> "_OwnedCArray":
        """Returns opaque mappings handle. Use with compile(). Auto-frees on close/del."""
        count = _u16()
        ptr = _lib.cdbc_mappings_create(mapping._ptr, self._ptr, ctypes.byref(count))
        return _OwnedCArray(ptr, count.value, _lib.cdbc_mappings_free)

    def detect_composites(self, mapping: Mapping) -> "_OwnedCArray":
        """Returns opaque composites handle. Use with compile(). Auto-frees on close/del."""
        count = _u16()
        ptr = _lib.cdbc_composites_create(mapping._ptr, self._ptr, ctypes.byref(count))
        return _OwnedCArray(ptr, count.value, _lib.cdbc_composites_free)

    def to_raw(self) -> "_OwnedCArray":
        """Returns opaque raw messages handle. Use with compile(). Auto-frees on close/del."""
        count = _u16()
        ptr = _lib.cdbc_raw_messages_create(self._ptr, ctypes.byref(count))
        return _OwnedCArray(ptr, count.value, _lib.cdbc_raw_messages_free)


class Decoder:
    """CAN frame decoder bound to a schema."""
    def __init__(self, schema: Schema):
        self._schema = schema
        self._ptr = _lib.cdbc_decoder_create(schema._ptr)
        if not self._ptr:
            raise ValueError("Failed to create decoder")

    def __del__(self):
        if hasattr(self, "_ptr") and self._ptr:
            _lib.cdbc_decoder_free(self._ptr)
            self._ptr = None

    def decode(self, can_id: int, data: bytes, max_signals: int = 256) -> list[DecodedSignal]:
        buf = (ctypes.c_uint8 * len(data))(*data)
        out = (_Decoded * max_signals)()
        n = _lib.cdbc_decode(self._ptr, can_id, buf, len(data), out, max_signals)
        return [DecodedSignal(out[i]) for i in range(n)]

    def reset(self):
        _lib.cdbc_decoder_reset(self._ptr)
