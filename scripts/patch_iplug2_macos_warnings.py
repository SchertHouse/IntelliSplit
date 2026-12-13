import sys
from pathlib import Path


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit("Usage: patch_iplug2_macos_warnings.py <iPlug2-root>")

    root = Path(sys.argv[1])
    if not root.is_dir():
        raise SystemExit(f"iPlug2 checkout not found: {root}")

    replacements = [
        (
            Path("IPlug/AUv2/IPlugAU.cpp"),
            "#include <algorithm>\n#include <CoreMIDI/CoreMIDI.h>\n",
            "#include <algorithm>\n#include <vector>\n#include <CoreMIDI/CoreMIDI.h>\n",
        ),
        (
            Path("IPlug/AUv2/IPlugAU.cpp"),
            """      CFStringRef inStr = *(CFStringRef*) pData;
      CFIndex bufferSize = CFStringGetLength(inStr) + 1; // The +1 is for having space for the string to be NUL terminated
      char buffer[bufferSize];
      if (CFStringGetCString(inStr, buffer, bufferSize, kCFStringEncodingUTF8))
      {
          mTrackName.Set(buffer);
      }
""",
            """      CFStringRef inStr = *(CFStringRef*) pData;
      CFIndex bufferSize = CFStringGetLength(inStr) + 1; // The +1 is for having space for the string to be NUL terminated
      std::vector<char> buffer(static_cast<std::size_t>(bufferSize));
      if (CFStringGetCString(inStr, buffer.data(), bufferSize, kCFStringEncodingUTF8))
      {
          mTrackName.Set(buffer.data());
      }
""",
        ),
        (
            Path("Dependencies/IGraphics/MetalNanoVG/src/nanovg_mtl.h"),
            "enum MNVGTarget mnvgTarget();",
            "enum MNVGTarget mnvgTarget(void);",
        ),
        (
            Path("Dependencies/IGraphics/MetalNanoVG/src/nanovg_mtl.m"),
            "enum MNVGTarget mnvgTarget() {",
            "enum MNVGTarget mnvgTarget(void) {",
        ),
        (
            Path("Dependencies/IGraphics/MetalNanoVG/src/nanovg_mtl.m"),
            """  _viewPortSize = (vector_uint2){lroundf(width * devicePixelRatio),
                                 lroundf(height * devicePixelRatio)};""",
            """  _viewPortSize = (vector_uint2){(unsigned int)lroundf(width * devicePixelRatio),
                                 (unsigned int)lroundf(height * devicePixelRatio)};""",
        ),
    ]

    updated_contents = {}
    for relative_path, old, new in replacements:
        path = root / relative_path
        content = updated_contents.get(path)
        if content is None:
            content = path.read_text(encoding="utf-8")
        if content.count(old) != 1:
            raise SystemExit(
                f"Expected exactly one warning-fix location in {path}, "
                f"found {content.count(old)}."
            )
        updated_contents[path] = content.replace(old, new, 1)

    for path, content in updated_contents.items():
        path.write_text(content, encoding="utf-8")


if __name__ == "__main__":
    main()
