"""Zips a folder with forward slashes (Windows PowerShell's Compress-Archive writes backslashes).
    python zip_folder.py <folder> <out.zip>     the folder itself is the zip's top folder"""
import os, sys, zipfile
src, out = os.path.abspath(sys.argv[1]), sys.argv[2]
base = os.path.dirname(src)
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for d, _, files in os.walk(src):
        for f in sorted(files):
            p = os.path.join(d, f)
            z.write(p, os.path.relpath(p, base).replace(os.sep, "/"))
