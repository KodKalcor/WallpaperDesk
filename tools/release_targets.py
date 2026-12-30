"""Architectures shipped with the native desktop applications."""
import struct

windows = ("x64", "x86", "arm64")
# Debian package architecture, ELF e_machine, dynamic loader.
linux = {
    "x64": ("amd64", 62, b"/lib64/ld-linux-x86-64.so.2"),
    "arm64": ("arm64", 183, b"/lib/ld-linux-aarch64.so.1"),
}


def validate_linux(arch, code):
    """Check that the archive name matches the ELF64 little-endian glibc executable."""
    _, machine, loader = linux[arch]
    if len(code) < 64 or code[:7] != b"\x7fELF\x02\x01\x01":
        raise ValueError(f"Expected a 64-bit Linux executable for {arch}")
    kind, actual, _, entry, offset = struct.unpack_from("<HHIQQ", code, 16)
    stride, count = struct.unpack_from("<HH", code, 54)
    if kind not in (2, 3) or actual != machine or not entry or stride != 56 or offset + count*stride > len(code):
        raise ValueError(f"Wrong or invalid ELF architecture for Linux {arch}")
    interpreters = []
    for pos in range(offset, offset + count*stride, stride):
        typ, _, start, _, _, size = struct.unpack_from("<IIQQQQ", code, pos)
        if typ == 3:  # PT_INTERP
            if start + size > len(code):
                raise ValueError("Truncated dynamic loader path")
            interpreters.append(code[start:start + size])
    if interpreters != [loader + b"\0"] or b"GLIBC_" not in code or b"libc.so.6\0" not in code:
        raise ValueError(f"Expected the glibc loader for Linux {arch}")
