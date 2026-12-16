#!/usr/bin/env python3
# ============================================================
# 把 d8 产物与 .so 塞进 aapt2 生成的 APK（本质是 zip 追加）
#   用法: pack_apk.py <base.apk> <out.apk> <classes.dex> <abi> <lib.so>
# ============================================================

import os
import shutil
import sys
import zipfile


def main() -> int:
    if len(sys.argv) < 6:
        print("usage: pack_apk.py base.apk out.apk classes.dex abi libso")
        return 2

    base_apk, out_apk, dex_path, abi, lib_path = sys.argv[1:6]
    if not os.path.isfile(base_apk):
        print("missing base apk:", base_apk)
        return 1
    for p in (dex_path, lib_path):
        if not os.path.isfile(p):
            print("missing input:", p)
            return 1

    # 复制一份再追加，避免破坏 aapt2 的原始产物
    shutil.copyfile(base_apk, out_apk)

    with zipfile.ZipFile(out_apk, "a", zipfile.ZIP_DEFLATED) as z:
        z.write(dex_path, "classes.dex")
        # .so 走存储压缩率会低，但仍压缩以减小体积；Android 5.0+ 支持压缩的 so
        z.write(lib_path, "lib/%s/%s" % (abi, os.path.basename(lib_path)))

    print("packed:", out_apk)
    return 0


if __name__ == "__main__":
    sys.exit(main())
