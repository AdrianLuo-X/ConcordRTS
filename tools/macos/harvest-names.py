"""Collect candidate MIX entry names for MixExport.

MIX archives store only a CRC of each filename. Candidates come from file
names the engine source mentions, from the game directory itself, and from
identifiers in exported INI files combined with the asset extensions the
engine loads. Unmatched candidates are harmless.

usage: harvest-names.py <source dir> <output file> [data dir]...
"""
import os
import re
import sys

EXTENSIONS = ("mix ini csf pal shp bik map mmx yro pkt txt bmp fnt bag idx vxl hva "
              "tem sno urb des lun ubn wav aud pcx cps mpr str dat tmp cfg").split()
INI_ASSET_EXTENSIONS = "shp vxl hva pal mix ini map mmx yro wav bik pcx cps tem sno urb des lun ubn".split()
FILE_NAME = re.compile(r"([A-Za-z0-9_\-~ ]{1,40}\.(?:%s))\b" % "|".join(EXTENSIONS), re.I)
IDENTIFIER = re.compile(r"[A-Za-z0-9_\-]{1,32}")

ARCHIVES = """ra2 ra2md language langmd multi multimd theme thememd maps01 maps02 mapsmd03 wdt
expandmd01 expandmd02 expandmd06 local localmd cache cachemd conquer conqmd load loadmd
sidec01 sidec02 sidec01md sidec02md sidenc01 sidenc02 cameo cameomd generic genermd neutral ntrlmd
sno snow snowmd tem temperat tempmd urb urban urbanmd des desert lun lunar ubn urbann
isodes isodesmd isogen isogenmd isolun isolunmd isosnow isosnomd isotemp isotemmd isourb isourbmd
isoubn isoubnmd audio audiomd marble marblemd sounds soundsmd mouse shell shellmd
ecache01 ecachemd elocal01 elocalmd""".split()
INI_FILES = """rules rulesmd art artmd sound soundmd eva evamd theme thememd ai aimd battle battlemd
mapsel mapselmd missions missionsmd mpmodes mpmodesmd coopcamp coopcampmd rmg rmgmd
keyboard keyboardmd ui uimd""".split()
OTHER_FILES = """ra2.csf ra2md.csf stringtable00.csf audio.bag audio.idx audiomd.bag audiomd.idx
game.fnt credits.txt creditsmd.txt missions.pkt missionsmd.pkt multi.pkt multimd.pkt""".split()


def main(argv):
    if len(argv) < 3:
        sys.exit(__doc__)
    source, output, data_dirs = argv[1], argv[2], argv[3:]
    names = set()

    def add(name):
        name = name.strip().strip('"').lower()
        if name and len(name) < 60 and "/" not in name and "\\" not in name:
            names.add(name)

    for root, _, files in os.walk(source):
        for file in files:
            if file.endswith((".cpp", ".h", ".inl", ".inc")):
                with open(os.path.join(root, file), errors="ignore") as stream:
                    for match in FILE_NAME.findall(stream.read()):
                        add(match)
    for data_dir in data_dirs:
        for root, _, files in os.walk(data_dir):
            for file in files:
                add(file)
                if not file.lower().endswith((".ini", ".txt", ".csv")):
                    continue
                with open(os.path.join(root, file), errors="ignore") as stream:
                    text = stream.read()
                for match in FILE_NAME.findall(text):
                    add(match)
                for token in set(IDENTIFIER.findall(text)):
                    for extension in INI_ASSET_EXTENSIONS:
                        add(token + "." + extension)
    for name in ARCHIVES:
        add(name + ".mix")
    for name in INI_FILES:
        add(name + ".ini")
    for name in OTHER_FILES:
        add(name)

    with open(output, "w") as stream:
        stream.write("\n".join(sorted(names)) + "\n")
    print("%d candidate names" % len(names))


if __name__ == "__main__":
    main(sys.argv)
