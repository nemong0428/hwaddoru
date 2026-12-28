#!/usr/bin/env python3
"""Build the standalone LAME 3.100 CLI for Hwaddoru on Windows x64.

Run from the source archive's root. Arguments are paths to the LLVM-MinGW UCRT
bin directory and a new build directory, respectively. The modified frontend
is licensed under the same terms as the original (LGPL-2.0-or-later, COPYING).
"""
import argparse
from pathlib import Path
import hashlib
import os
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("bin", type=Path)
parser.add_argument("build", type=Path)
args = parser.parse_args()
tools = args.bin.resolve()
build = args.build.resolve()
archive = Path("app/ThirdParty/lame_3.100.orig.tar.gz").resolve()
if hashlib.sha256(archive.read_bytes()).hexdigest() != "ddfe36cab873794038ae2c1210557ad34857a4b6bdc515785d1da9e175b1da1e":
    raise RuntimeError("Expected the LAME 3.100 source archive from app/ThirdParty")
build.mkdir(parents=True)
subprocess.run(["tar", "-xzf", archive], cwd=build, check=True)
source = build / "lame-3.100"

# Use LAME's native Windows UTF-16 entry point also when targeting MinGW.
# Keep UTF-8 internal filenames intact, even on a non-UTF-8 system locale.
notice = "/* Hwaddoru, 2026-12-20. Windows Unicode filenames with LLVM-MinGW. */\n"
main = source / "frontend/main.c"
body = main.read_text()
body = body.replace("#if defined( _WIN32 ) && !defined(__MINGW32__)\n/* Idea",
                    "#if defined(_WIN32)\n/* Idea")
body = body.replace("  utf8_argv = calloc(argc, sizeof(char*));",
                    "  utf8_argv = calloc(argc + 1, sizeof(char*));\n  if (!utf8_argv) return 1;")
body = body.replace("    utf8_argv[i] = unicodeToUtf8(argv[i]);", """    utf8_argv[i] = unicodeToUtf8(argv[i]);
    if (!utf8_argv[i] || strlen(utf8_argv[i]) > PATH_MAX - 8) {
      while (i >= 0) free(utf8_argv[i--]);
      free(utf8_argv);
      return 1;
    }""")
body = body.replace("    else {\n        fh = fopen(file, mode);\n    }\n", "")
# Disable the optional legacy 8.3-to-long-name lookup via FindFirstFileA.
# It can reinterpret UTF-8 as the system codepage before the wide open.
i = body.index("dosToLongFileName(char *fn)\n{")
j = body.index("\nBOOL\nSetPriorityClassMacro", i)
body = body[:i] + "dosToLongFileName(char *fn)\n{\n    (void)fn;\n}\n" + body[j:]
main.write_text(notice + body)
header = source / "frontend/main.h"
# Up to 3 UTF-8 bytes for each UTF-16 code unit of a normal Windows path.
header.write_text(notice + header.read_text().replace(
    "#ifndef PATH_MAX\n#define PATH_MAX 1024",
    "#if defined(__MINGW32__)\n#undef PATH_MAX\n#endif\n#ifndef PATH_MAX\n#define PATH_MAX 1024"))
env = dict(os.environ, PATH=str(tools) + os.pathsep + os.environ["PATH"],
           CC="x86_64-w64-mingw32-clang", AR="llvm-ar", RANLIB="llvm-ranlib",
           CFLAGS="-O3 -DNDEBUG -fno-common", LDFLAGS="-static")
subprocess.run([source / "configure", "--disable-shared", "--enable-static",
                "--disable-nasm", "--disable-decoder", "--disable-cpml",
                "--host=x86_64-w64-mingw32"], cwd=build, env=env, check=True)
subprocess.run(["make", "-j4", "LDFLAGS=-static -municode -Wl,--stack,4194304"], cwd=build, env=env, check=True)
binary = build / "frontend/lame.exe"
out = subprocess.check_output([tools / "llvm-readobj", "--coff-imports", binary], text=True)
for name in ("_wfopen", "WideCharToMultiByte", "MultiByteToWideChar", "__p___wargv"):
    if "Symbol: " + name + " " not in out:
        raise RuntimeError("Missing wide Windows entry point or file API: " + name)
print(binary)
print(hashlib.sha256(binary.read_bytes()).hexdigest())
