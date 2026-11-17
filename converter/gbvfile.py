# Halim Jarrar, 2026. GPL-3.0-or-later.
"""The .gbvideo container, format 1.0 (docs/gbvideo-format.md): header,
keyframe index and packets. Used by the converter to write files and by the
tests and `gbvconv.py --info` to read them. Readers refuse other major
versions and unknown video modes (a newer minor version only adds fields in
space that is zero in 1.0, so it is read)."""
import struct

MAGIC = b'GBVIDEO\0'
FORMAT_MAJOR, FORMAT_MINOR = 1, 0
SECTOR = 512
VIDEO_MODE_VQ = 0          # Ausar's VQ codec, RGB555 (GBA mode 3): gbavideo 1.0-1.3; refused since 2.0
VIDEO_MODE_VQ8 = 1         # the same VQ, 256-colour palette per I-frame (GBA mode 4, two screen buffers): 2.0
FLAG_SKIPPABLE = 1         # header flags: odd frames of each GOP are not references
AUDIO_NONE, AUDIO_PCM8, AUDIO_ADPCM4, AUDIO_GAC = 0, 1, 2, 3   # GAC: 2.0, gbamp3's GAC v4, one block per packet
PKT_PAD, PKT_I, PKT_P = 0, 1, 2
PKT_SKIPPABLE = 1
PKT_HEADER = 8
INDEX_ENTRY = 32
MAX_PACKET = 16384
HEADER_FMT = '<8sHHHHIIIBBBBIIIIIIQIIHHIHH'
# offset: 0 magic, 8 major, 10 minor, 12 width, 14 height, 16 fps num, 20 fps den, 24 frames,
# 28 audio format, 29 channels, 30 video mode, 31 reserved, 32 audio rate, 36 timer reload,
# 40 index offset, 44 index entries, 48 data offset, 52 flags, 56 data bytes (u64),
# 64 largest packet, 68 audio samples, 72 picture top line, 74 codebook entries, 76 peak bytes per window,
# 80 picture lines (the picture inside the coded height; 0: all of it), 82 reserved
HEADER_FIELDS = ('magic', 'major', 'minor', 'width', 'height', 'fps_num', 'fps_den', 'frames',
                 'audio_format', 'audio_channels', 'video_mode', 'reserved', 'audio_rate', 'audio_reload',
                 'index_offset', 'index_count', 'data_offset', 'flags', 'data_bytes', 'max_packet',
                 'audio_samples', 'y_offset', 'codebook', 'peak_bytes', 'picture_height', 'reserved2')
assert struct.calcsize(HEADER_FMT) == 84
ENCODER_AT, ENCODER_LEN = 96, 32
TITLE_AT, TITLE_LEN = 128, 128


class FormatError(Exception):
    pass


def audio_bytes(fmt, samples):
    """Bytes of a packet's audio payload (before its padding to 4 bytes)."""
    if fmt == AUDIO_PCM8:
        return samples
    if fmt == AUDIO_ADPCM4:
        return (samples + 1) // 2
    return 0


def pad4(n):
    return (n + 3) & ~3


def packet_bytes(fmt, samples, video):
    return PKT_HEADER + pad4(audio_bytes(fmt, samples)) + pad4(video)


def build_header(info):
    h = bytearray(SECTOR)
    vals = dict(info, magic=MAGIC, major=info.get('major', FORMAT_MAJOR), minor=info.get('minor', FORMAT_MINOR),
                reserved=0, reserved2=0, picture_height=info.get('picture_height', 0),
                audio_channels=1 if info['audio_format'] else 0)
    struct.pack_into(HEADER_FMT, h, 0, *[vals[k] for k in HEADER_FIELDS])
    tag = info.get('encoder', '').encode()[:ENCODER_LEN - 1]
    h[ENCODER_AT:ENCODER_AT + len(tag)] = tag
    title = info.get('title', '').encode('utf-8')[:TITLE_LEN - 1]
    h[TITLE_AT:TITLE_AT + len(title)] = title
    return bytes(h)


def index_entry(frame, audio_sample, offset, pred, step, gop_bytes):
    return struct.pack('<IIQhBBIQ', frame, audio_sample, offset, pred, step, 0, gop_bytes, 0)


def parse_header(b, file_size=None):
    """Header dict from the first sector; FormatError for anything a 1.x player would refuse."""
    if len(b) < SECTOR or b[:8] != MAGIC:
        raise FormatError('not a .gbvideo file')
    h = dict(zip(HEADER_FIELDS, struct.unpack_from(HEADER_FMT, b, 0)))
    h['encoder'] = b[ENCODER_AT:ENCODER_AT + ENCODER_LEN].split(b'\0')[0].decode('ascii', 'replace')
    h['title'] = b[TITLE_AT:TITLE_AT + TITLE_LEN].split(b'\0')[0].decode('utf-8', 'replace')
    if h['major'] != FORMAT_MAJOR:
        raise FormatError(f'unsupported format version {h["major"]}.{h["minor"]} (this reads {FORMAT_MAJOR}.x)')
    if h['video_mode'] == VIDEO_MODE_VQ:
        raise FormatError('old video mode (gbavideo 1.x, 32768 colours): convert it again')
    if h['video_mode'] != VIDEO_MODE_VQ8:
        raise FormatError(f'unsupported video mode {h["video_mode"]}')
    if h['width'] != 240 or not 8 <= h['height'] <= 160 or h['height'] % 8:
        raise FormatError('unsupported picture size')
    if not h['fps_num'] or not h['fps_den'] or not h['frames']:
        raise FormatError('bad frame rate or count')
    if h['audio_format'] > AUDIO_GAC:
        raise FormatError('unsupported audio')
    if h['max_packet'] > MAX_PACKET:
        raise FormatError('packets too large')
    if h['picture_height'] > h['height']:
        raise FormatError('bad picture height')
    if h['data_offset'] % SECTOR or h['index_offset'] % SECTOR or h['y_offset'] + h['height'] > 160:
        raise FormatError('bad layout')
    if file_size is not None and h['data_offset'] + h['data_bytes'] > file_size:
        raise FormatError('file is truncated')
    return h


def read_index(f, h):
    f.seek(h['index_offset'])
    raw = f.read(h['index_count'] * INDEX_ENTRY)
    out = []
    for i in range(h['index_count']):
        fr, a, off, pred, step, _, gb, _ = struct.unpack_from('<IIQhBBIQ', raw, i * INDEX_ENTRY)
        out.append(dict(frame=fr, audio=a, offset=off, pred=pred, step=step, gop_bytes=gb))
    return out


def read(path):
    """(header, index) of a file."""
    import os
    with open(path, 'rb') as f:
        h = parse_header(f.read(SECTOR), os.fstat(f.fileno()).st_size)
        return h, read_index(f, h)


def packets(path, h, start=None, count=None):
    """Yields (offset, kind, flags, audio_samples, audio_payload, video_payload) from the data
    area (from `start`, a sector-aligned packet offset, when given)."""
    end = h['data_offset'] + h['data_bytes']
    pos = h['data_offset'] if start is None else start
    n = 0
    with open(path, 'rb') as f:
        while pos + PKT_HEADER <= end and (count is None or n < count):
            f.seek(pos)
            hd = f.read(PKT_HEADER)
            if hd[0] == PKT_PAD:
                pos = (pos + SECTOR) & ~(SECTOR - 1)
                continue
            if h['audio_format'] == AUDIO_GAC:        # u16 video bytes, u16 sound bytes
                kind, flags, ns, vb, ab = struct.unpack('<BBHHH', hd)
            else:
                kind, flags, ns, vb = struct.unpack('<BBHI', hd)
                ab = audio_bytes(h['audio_format'], ns)
            body = f.read(pad4(ab) + pad4(vb))
            yield pos, kind, flags, ns, body[:ab], body[pad4(ab):pad4(ab) + vb]
            pos += PKT_HEADER + pad4(ab) + pad4(vb)
            n += 1
