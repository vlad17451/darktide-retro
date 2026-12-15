from codecs import BOM_UTF8


def entries(data):
    if len(data) > 1024 * 1024 or b"\0" in data:
        raise ValueError("Invalid mod load order.")
    lines = data.removeprefix(BOM_UTF8).splitlines(keepends=True)
    positions = []
    for index, line in enumerate(lines):
        name = line.strip()
        if name == b"retro" or (name.startswith(b"--") and name[2:].strip() == b"retro"):
            positions.append(index)
    if len(positions) > 1:
        raise ValueError("Duplicate retro entries in the mod load order.")
    return lines, positions[0] if positions else None


def combine(original, lines):
    return (BOM_UTF8 if original.startswith(BOM_UTF8) else b"") + b"".join(lines)


def enable(data):
    lines, position = entries(data)
    if position is not None:
        line = lines[position]
        lines[position] = b"retro" + line[len(line.rstrip(b"\r\n")):]
    else:
        newline = b"\r\n" if b"\r\n" in data else b"\n"
        if lines and not lines[-1].endswith(b"\n"):
            lines.append(newline)
        lines.append(b"retro" + newline)
    updated = combine(data, lines)
    entries(updated)
    return updated


def restore(original, current):
    if not current or current == original or current == enable(original):
        return original
    lines, position = entries(current)
    if position is None:
        return current
    before, previous = entries(original)
    if previous is None:
        lines.pop(position)
    else:
        ending = b"\r\n" if lines[position].endswith(b"\r\n") else b"\n"
        lines[position] = before[previous].rstrip(b"\r\n") + ending
    return combine(current, lines)
