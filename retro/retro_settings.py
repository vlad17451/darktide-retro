import json
import re


TOKEN = re.compile(
    r'(?P<skip>[\s,\ufeff]+|//[^\n]*|/\*[\s\S]*?\*/)|'
    r'"(?:[^"\\]|\\.)*"|[^\s,={}\[\]"/]+|[={}\[\]]'
)
PAIRS = {"{": "}", "[": "]"}
LOD = 0.5
WINDOW = {
    "screen_mode": '"window"', "fullscreen": "false", "borderless_fullscreen": "false",
    "screen_resolution": "[1280 720]", "last_windowed_resolution": "[1280 720]",
}


def profile(*, native=False):
    master = {
        "dlss_master": "off", "dlss": 0, "dlss_g": 0, "fsr": 1, "fsr2": 0, "xess": 0,
        "anti_aliasing_solution": 2,
    }
    render = {
        "lod_object_multiplier": LOD, "dlss_enabled": False, "dlss_g_enabled": False,
        "ffx_frame_gen_enabled": False, "fsr_enabled": True, "fsr_quality": 1, "fsr2_enabled": False,
        "xess_enabled": False, "taa_enabled": True, "fxaa_enabled": False, "jitter_enabled": True,
        "upscaling_enabled": False, "upscaling_quality": "performance",
    }
    if native:
        master.update(fsr=0, anti_aliasing_solution=0)
        render.update(fsr_enabled=False, fsr_quality=0, taa_enabled=False, jitter_enabled=False)
    return {"master_render_settings": master, "render_settings": render}


def tokens(text):
    position = 0
    while position < len(text):
        token = TOKEN.match(text, position)
        if not token:
            raise ValueError("Invalid string or comment in settings.")
        position = token.end()
        if not token.lastgroup:
            yield token


def members(items):
    result = {}
    index = 0
    while index < len(items):
        if index + 2 >= len(items) or items[index + 1][0] != "=" or items[index + 2][0] == "=":
            raise ValueError("Invalid settings entry.")
        name = items[index][0]
        if name.startswith('"'):
            name = json.loads(name)
        if name in result:
            raise ValueError(f"Duplicate setting {name}.")
        index += 2
        first = index
        stack = []
        while True:
            token = items[index][0]
            if token in PAIRS:
                stack.append(PAIRS[token])
            elif token in ("}", "]") and (not stack or stack.pop() != token):
                raise ValueError("Unbalanced settings block.")
            index += 1
            if not stack:
                break
            if index == len(items):
                raise ValueError("Incomplete settings block.")
        result[name] = items[first:index]
    return result


def edit(data, changes):
    text = data.decode("utf-8")
    root = members(list(tokens(text)))
    newline = "\r\n" if "\r\n" in text else "\n"
    edits = []
    for group, values in changes.items():
        section = root.get(group)
        if not section or section[0][0] != "{":
            raise ValueError(f"Missing settings group {group}.")
        current = members(section[1:-1])
        additions = []
        for name, value in values.items():
            field = current.get(name)
            encoded = json.dumps(value, allow_nan=False)
            if not field:
                additions.append(f"\t{name} = {encoded}{newline}")
                continue
            if len(field) != 1:
                raise ValueError(f"Expected a single value for {group}.{name}.")
            edits.append((*field[0].span(), encoded))
        if additions:
            end = section[-1].start()
            start = text.rfind("\n", 0, end) + 1
            if text[start:end].strip():
                start = end
                additions.insert(0, newline)
            edits.append((start, start, "".join(additions)))
    for start, end, replacement in sorted(edits, reverse=True):
        text = text[:start] + replacement + text[end:]
    return text.encode("utf-8")


def windowed(data, *, require_existing=True, size=None):
    text = data.decode("utf-8")
    root = members(list(tokens(text)))
    edits = []
    missing = []
    window = dict(WINDOW)
    if size:
        window.update(screen_resolution=f"[{size[0]} {size[1]}]", last_windowed_resolution=f"[{size[0]} {size[1]}]")
    for key, target in window.items():
        field = root.get(key)
        if not field and not require_existing:
            missing.append(f"{key} = {target}")
            continue
        if not field:
            raise ValueError(f"missing display setting {key}")
        edits.append((field[0].start(), field[-1].end(), target))
    for start, end, value in sorted(edits, reverse=True):
        text = text[:start] + value + text[end:]
    if missing:
        newline = "\r\n" if "\r\n" in text else "\n"
        text += newline + newline.join(missing) + newline
    return text.encode("utf-8")


def preset(data, *, native=True):
    return edit(windowed(data, require_existing=False), profile(native=native))
