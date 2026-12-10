"""Validated source-region helpers for the headless overlay harness.

These helpers extract narrowly marked production C++ regions for the existing
headless test translation unit. They do not parse C++ generally; brace matching
only needs to identify a balanced function body and therefore skips comments
and string/character literals.
"""


def marker_at(source: str, marker: str, label: str, start_at: int = 0) -> int:
    position = source.find(marker, start_at)
    if position < 0:
        raise RuntimeError(
            f"Overlay test could not find production marker for {label}: {marker!r}"
        )
    return position


def source_region(
    source: str,
    start_marker: str,
    end_marker: str,
    label: str,
    start_at: int = 0,
) -> str:
    start = marker_at(source, start_marker, label + " start", start_at)
    end = marker_at(
        source, end_marker, label + " end", start + len(start_marker)
    )
    if end <= start:
        raise RuntimeError(
            f"Overlay test found an invalid production source range for {label}."
        )
    return source[start:end]


def marker_before(source: str, marker: str, label: str, before_at: int) -> int:
    position = source.rfind(marker, 0, before_at)
    if position < 0:
        raise RuntimeError(
            f"Overlay test could not find the preceding production marker "
            f"for {label}: {marker!r}"
        )
    return position


def braced_region(source: str, start_marker: str, label: str) -> str:
    start = marker_at(source, start_marker, label + " start")
    body = marker_at(source, "{", label + " opening brace", start)

    depth = 0
    position = body
    state = "code"
    while position < len(source):
        current = source[position]
        following = source[position + 1] if position + 1 < len(source) else ""

        if state == "line_comment":
            if current == "\n":
                state = "code"
            position += 1
            continue

        if state == "block_comment":
            if current == "*" and following == "/":
                state = "code"
                position += 2
            else:
                position += 1
            continue

        if state in ("string", "character"):
            if current == "\\\\":
                # Skip the escaped character too, so an escaped quote cannot
                # terminate the literal and braces inside it remain inert.
                position += 2
                continue
            if (state == "string" and current == '"') or (
                state == "character" and current == "'"
            ):
                state = "code"
            position += 1
            continue

        # C++ raw string literals: R"delimiter(contents)delimiter". Detect
        # the R" marker wherever it appears, including u8R and L prefixes.
        if current == "R" and following == '"':
            delimiter_start = position + 2
            opening_paren = source.find("(", delimiter_start)
            if opening_paren < 0:
                raise RuntimeError(
                    f"Overlay test found an invalid raw string in {label}."
                )
            delimiter = source[delimiter_start:opening_paren]
            if any(ch.isspace() or ch in "()\\" for ch in delimiter):
                # Not a valid raw-string delimiter; treat R as ordinary code.
                position += 1
                continue
            closing = ")" + delimiter + '"'
            closing_start = source.find(closing, opening_paren + 1)
            if closing_start < 0:
                raise RuntimeError(
                    f"Overlay test found an unterminated raw string in {label}."
                )
            position = closing_start + len(closing)
            continue

        if current == "/" and following == "/":
            state = "line_comment"
            position += 2
        elif current == "/" and following == "*":
            state = "block_comment"
            position += 2
        elif current == '"':
            state = "string"
            position += 1
        elif current == "'":
            state = "character"
            position += 1
        elif current == "{":
            depth += 1
            position += 1
        elif current == "}":
            depth -= 1
            position += 1
            if depth == 0:
                return source[start:position]
        else:
            position += 1

    raise RuntimeError(
        f"Overlay test found an unterminated production function for {label}."
    )
