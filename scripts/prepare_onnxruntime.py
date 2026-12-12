#!/usr/bin/env python3
"""Fetch the pinned ONNX Runtime package and stage native assets for a plugin build."""

import argparse
import hashlib
import shutil
import subprocess
import tempfile
import urllib.request
import zipfile
from pathlib import Path, PurePosixPath


ROOT = Path(__file__).resolve().parents[1]
PACKAGE_URL = (
    "https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/"
    "{version}/microsoft.ml.onnxruntime.{version}.nupkg"
)


def safe_copy(archive, member: str, destination: Path) -> None:
    source_path = PurePosixPath(member)
    if source_path.is_absolute() or ".." in source_path.parts:
        raise ValueError(f"Unsafe package path: {member}")
    entry = archive.getinfo(member)
    if entry.is_dir():
        raise ValueError(f"Expected a file in ONNX Runtime package: {member}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with archive.open(entry) as source, destination.open("wb") as target:
        shutil.copyfileobj(source, target)


def stage(platform: str, output: Path, package_path: Path | None) -> None:
    version = (ROOT / "dependencies" / "onnxruntime.version").read_text(encoding="ascii").strip()
    expected_hash = (ROOT / "dependencies" / "onnxruntime.sha256").read_text(encoding="ascii").strip().lower()
    output.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="intellisplit-onnxruntime-") as temp_dir:
        package = package_path
        if package is None:
            package = Path(temp_dir) / f"microsoft.ml.onnxruntime.{version}.nupkg"
            urllib.request.urlretrieve(PACKAGE_URL.format(version=version), package)

        hasher = hashlib.sha256()
        with package.open("rb") as package_file:
            for chunk in iter(lambda: package_file.read(1024 * 1024), b""):
                hasher.update(chunk)
        digest = hasher.hexdigest()
        if digest.lower() != expected_hash:
            raise RuntimeError(f"ONNX Runtime package SHA256 mismatch: {digest}")

        with zipfile.ZipFile(package) as archive:
            members = set(archive.namelist())
            include_prefix = "build/native/include/"
            include_files = sorted(name for name in members if name.startswith(include_prefix) and not name.endswith("/"))
            if not include_files:
                raise RuntimeError("Pinned package has no ONNX Runtime C++ headers")
            for member in include_files:
                relative = PurePosixPath(member).relative_to(include_prefix)
                safe_copy(archive, member, output / "include" / Path(*relative.parts))

            if platform == "windows":
                for package_arch, output_arch in (("win-x64", "x64"), ("win-x86", "Win32")):
                    native_prefix = f"runtimes/{package_arch}/native/"
                    for name in ("onnxruntime.dll", "onnxruntime_providers_shared.dll", "onnxruntime.lib"):
                        member = native_prefix + name
                        if member not in members:
                            raise RuntimeError(f"Pinned package is missing {member}")
                        category = "lib" if name.endswith(".lib") else "bin"
                        safe_copy(archive, member, output / category / output_arch / name)
                return

            staged_libraries = []
            for architecture, package_arch in (("arm64", "osx-arm64"), ("x86_64", "osx-x64")):
                member = f"runtimes/{package_arch}/native/libonnxruntime.dylib"
                if member not in members:
                    raise RuntimeError(f"Pinned package is missing {member}")
                staged = Path(temp_dir) / architecture / "libonnxruntime.dylib"
                safe_copy(archive, member, staged)
                staged_libraries.append(staged)

            lipo = shutil.which("lipo")
            if not lipo:
                raise RuntimeError("lipo is required to create the universal macOS ONNX Runtime library")
            library = output / "lib" / "libonnxruntime.dylib"
            library.parent.mkdir(parents=True, exist_ok=True)
            subprocess.run(
                [lipo, "-create", str(staged_libraries[0]), str(staged_libraries[1]), "-output", str(library)],
                check=True,
            )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--platform", choices=("windows", "macos"), required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--package", type=Path, help="Use an already downloaded NuGet package")
    args = parser.parse_args()
    stage(args.platform, args.output.resolve(), args.package.resolve() if args.package else None)


if __name__ == "__main__":
    main()
