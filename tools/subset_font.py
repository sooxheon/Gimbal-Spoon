"""Make a small Pretendard font with only the characters the app uses.

The board has no internet, so the app cannot load Pretendard from a CDN. The full font
is ~2 MB; this keeps only the used characters (~100 KB) with all weights (variable font).

Run again after adding new Korean text to index.html / app.js / device-link.js:
    python -m pip install fonttools brotli     (once)
    python tools/subset_font.py
Then run tools/build_web_files.py and re-upload the firmware.

Font license: SIL Open Font License 1.1 (assets/Pretendard-LICENSE.txt).
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'assets' / 'PretendardVariable.woff2'
OUT = ROOT / 'assets' / 'fonts' / 'Pretendard-subset.woff2'
CHARS_OUT = OUT.with_suffix('.chars.txt')
TEXT_FILES = ['index.html', 'app.js', 'device-link.js', 'style.css']
# Always include: printable ASCII, common symbols, and all Hangul compatibility jamo.
EXTRA = ''.join(chr(c) for c in range(0x20, 0x7F)) + '·…–—‘’“”°±×÷→←↑↓▲▼■□●○※™©®μ²³' + \
        ''.join(chr(c) for c in range(0x3131, 0x3164))


def used_chars():
    text = ''.join((ROOT / f).read_text(encoding='utf-8') for f in TEXT_FILES if (ROOT / f).exists())
    return sorted(set(c for c in text + EXTRA if c.isprintable() and c not in '\r\n\t'))


def main():
    try:
        from fontTools import subset
        from fontTools.ttLib import TTFont
        import brotli  # noqa: F401  (needed for WOFF2)
    except ImportError:
        raise SystemExit('Install first:  python -m pip install fonttools brotli')
    chars = used_chars()
    opts = subset.Options()
    opts.flavor = 'woff2'
    opts.layout_features = ['*']
    font = TTFont(SOURCE)
    sub = subset.Subsetter(opts)
    sub.populate(unicodes=[ord(c) for c in chars])
    sub.subset(font)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    font.flavor = 'woff2'
    font.save(OUT)
    CHARS_OUT.write_text(''.join(chars), encoding='utf-8')
    hangul = sum('가' <= c <= '힣' for c in chars)
    print(f'{OUT.relative_to(ROOT)}: {OUT.stat().st_size // 1024} KB, {len(chars)} characters ({hangul} Hangul syllables)')


if __name__ == '__main__':
    main()
