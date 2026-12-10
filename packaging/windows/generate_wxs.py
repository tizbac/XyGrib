#!/usr/bin/env python3
#-----------------------------------------------------------------------------
# Generate a WiX 3 authoring file (.wxs) for the XyGrib MSI from a staged
# install tree (XyGrib.exe + data/ + the Qt DLLs windeployqt placed there).
#
# Usage:
#   generate_wxs.py <staging-dir> <output.wxs> [--version 1.2.7] [--name XyGrib]
#
# Component GUIDs are derived deterministically (uuid5 of the relative path)
# so repeated builds produce an identical MSI. The Product/Upgrade GUIDs are
# fixed constants - keep them stable across releases so upgrades work.
#
# Build with WiX 3:  candle -arch x64 out.wxs && light -arch x64 out.wixobj
#-----------------------------------------------------------------------------
import argparse
import os
import sys
import uuid
from xml.sax.saxutils import escape

# Fixed identities for XyGrib (do not change between releases).
UPGRADE_CODE = "{8E1B0C54-6D5A-4E37-9C41-2F7A0B6D9E12}"
PRODUCT_CODE = "{3F6A2D91-84C7-4B28-A5E0-6D1C9F47B803}"
STARTMENU_GUID = "{B2C4D6E8-0F12-4A34-9C56-7D8E0F1A2B34}"

NS = 'xmlns="http://schemas.microsoft.com/wix/2006/wi"'


def component_guid(relpath):
    u = uuid.uuid5(uuid.NAMESPACE_URL, "xygrib-msi-component:" + relpath)
    return "{%s}" % str(u).upper()


def ident(relpath):
    """Identifier-safe token (WiX ids may not contain dashes)."""
    return component_guid(relpath).replace("{", "").replace("}", "").replace("-", "")[:16]


def collect_files(staging):
    files = []
    for root, _dirs, names in os.walk(staging):
        for name in sorted(names):
            files.append(os.path.relpath(os.path.join(root, name), staging))
    files.sort()
    return files


def build_tree(files):
    """Nested dict: name -> {'__files__': [...], <subname>: {...}}"""
    tree = {}
    for rel in files:
        parts = rel.split(os.sep)
        node = tree
        for p in parts[:-1]:
            node = node.setdefault(p, {})
        node.setdefault("__files__", []).append(parts[-1])
    return tree


def emit_directory(out, name, node, rel, staging, depth, is_install):
    """Recursively emit one <Directory> level with the files it owns."""
    pad = "  " * depth
    did = "INSTALLFOLDER" if is_install else "D_" + ident(rel.replace(os.sep, "/"))
    out.append('%s<Directory Id="%s" Name="%s">' % (pad, did, escape(name)))

    for fname in sorted(node.get("__files__", [])):
        relpath = os.path.join(rel, fname) if rel else fname
        key = relpath.replace(os.sep, "/")
        source = os.path.join(staging, relpath)
        if fname == "XyGrib.exe" and is_install:
            out.append('%s  <Component Id="MainExecutable" Guid="%s" Win64="yes">'
                       % (pad, component_guid(key)))
            out.append('%s    <File Id="XyGribExe" Name="XyGrib.exe" KeyPath="yes" Source="%s" />'
                       % (pad, escape(source)))
            out.append('%s    <RemoveFolder Id="RemoveINSTALLFOLDER" On="uninstall" />' % pad)
            out.append('%s  </Component>' % pad)
        else:
            out.append('%s  <Component Id="C_%s" Guid="%s" Win64="yes">'
                       % (pad, ident(key), component_guid(key)))
            out.append('%s    <File Id="F_%s" Name="%s" Source="%s" />'
                       % (pad, ident(key), escape(fname), escape(source)))
            out.append('%s  </Component>' % pad)

    for sub in sorted(k for k in node if k != "__files__"):
        emit_directory(out, sub, node[sub],
                       os.path.join(rel, sub) if rel else sub,
                       staging, depth + 1, False)

    out.append("%s</Directory>" % pad)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("staging")
    ap.add_argument("output")
    ap.add_argument("--version", default="1.2.7")
    ap.add_argument("--name", default="XyGrib")
    args = ap.parse_args()

    staging = os.path.abspath(args.staging)
    exe = os.path.join(staging, "XyGrib.exe")
    if not os.path.isfile(exe):
        sys.exit("error: %s has no XyGrib.exe" % staging)

    # MSI versions are numeric; strip any pre-release suffix.
    numeric = args.version.split("-")[0]
    parts = numeric.split(".")
    while len(parts) < 4:
        parts.append("0")
    msi_version = ".".join(parts[:4])

    files = collect_files(staging)
    tree = build_tree(files)
    n_files = len(files)

    out = []
    w = out.append
    w('<?xml version="1.0" encoding="UTF-8"?>')
    w("<Wix %s>" % NS)
    w('  <Product Id="%s" Name="%s" Language="1033" Codepage="1252" '
      'Version="%s" Manufacturer="XyGrib" UpgradeCode="%s">'
      % (PRODUCT_CODE, escape(args.name), msi_version, UPGRADE_CODE))
    w('    <Package InstallerVersion="500" Compressed="yes" '
      'InstallScope="perMachine" />' )
    w('    <Media Id="1" Cabinet="xygrib.cab" EmbedCab="yes" />')
    w('    <MajorUpgrade DowngradeErrorMessage="A newer version of %s is already installed." />'
      % escape(args.name))
    w('    <Property Id="ARPPRODUCTICON" Value="XyGribIcon" />')
    w('    <Icon Id="XyGribIcon" SourceFile="%s" />' % escape(exe))
    w('    <Directory Id="TARGETDIR" Name="SourceDir">')
    w('      <Directory Id="ProgramFiles64Folder">')
    emit_directory(out, args.name, tree, "", staging, 3, True)
    w('      </Directory>')
    w('      <Directory Id="ProgramMenuFolder">')
    w('        <Directory Id="AppProgramsFolder" Name="%s">' % escape(args.name))
    w('          <Component Id="StartMenuComponent" Guid="%s">' % STARTMENU_GUID)
    w('            <Shortcut Id="StartMenuShortcut" Name="%s" '
      'Target="[INSTALLFOLDER]XyGrib.exe" WorkingDirectory="INSTALLFOLDER" />'
      % escape(args.name))
    w('            <RemoveFolder Id="RemoveAppProgramsFolder" On="uninstall" />')
    w('            <RegistryValue Root="HKCU" Key="Software\\XyGrib\\StartMenu" '
      'Name="Shortcut" Type="integer" Value="1" KeyPath="yes" />')
    w('          </Component>')
    w('        </Directory>')
    w('      </Directory>')
    w('    </Directory>')
    w('    <Feature Id="MainFeature" Title="%s" Level="1" Display="expand">'
      % escape(args.name))
    w('      <ComponentRef Id="MainExecutable" />')
    w('      <ComponentRef Id="StartMenuComponent" />')
    for rel in files:
        if rel == "XyGrib.exe":
            continue
        w('      <ComponentRef Id="C_%s" />' % ident(rel.replace(os.sep, "/")))
    w('    </Feature>')
    w('  </Product>')
    w('</Wix>')

    with open(args.output, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print("wrote %s: %d files, MSI version %s" % (args.output, n_files, msi_version))


if __name__ == "__main__":
    main()