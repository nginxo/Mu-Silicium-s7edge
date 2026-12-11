#!/usr/bin/env python3
# Genera il .reg con servizi + Critical Device Database per ufsexy e s7keys (aggira l'INF non firmato).
import sys
def hexs(s):   # REG_EXPAND_SZ come hex(2)
    b = (s + "\0").encode("utf-16-le")
    return "hex(2):" + ",".join("%02x" % x for x in b)
P = r"[HKEY_LOCAL_MACHINE\SYSTEM\ControlSet001"
o = ["Windows Registry Editor Version 5.00", ""]
def svc(name, group=None, wdf=False):
    o.append(P + r"\Services" + "\\" + name + "]")
    o.append('"Type"=dword:00000001'); o.append('"Start"=dword:00000003'); o.append('"ErrorControl"=dword:00000001')
    o.append('"ImagePath"=' + hexs(r"\SystemRoot\System32\drivers" + "\\" + name + ".sys"))
    if group: o.append('"Group"="%s"' % group)
    o.append("")
    if wdf:
        o.append(P + r"\Services" + "\\" + name + r"\Parameters]"); o.append("")
        o.append(P + r"\Services" + "\\" + name + r"\Parameters\Wdf]")
        o.append('"KmdfLibraryVersion"="1.19"'); o.append('"WdfMajorVersion"=dword:00000001'); o.append('"WdfMinorVersion"=dword:00000013'); o.append("")
def cddb(key, guid, service):
    o.append(P + r"\Control\CriticalDeviceDatabase" + "\\" + key + "]")
    o.append('"ClassGUID"="%s"' % guid); o.append('"Service"="%s"' % service); o.append("")
o.append(P + r"\Control\CriticalDeviceDatabase]"); o.append("")
svc("ufsexy", "SCSI miniport")
svc("s7keys", None, True)
cddb("acpi#smsg0001", "{4D36E97B-E325-11CE-B511-08002BE2CFB6}", "ufsexy")
cddb("acpi#smsg0002", "{4D36E97D-E325-11CE-B511-08002BE2CFB6}", "s7keys")
def multi(*a):
    b = ("\0".join(a) + "\0\0").encode("utf-16-le")
    return "hex(7):" + ",".join("%02x" % x for x in b)
def enum(hid, guid, cls, service):
    for k in (r"\Enum\ACPI", r"\Enum\ACPI" + "\\" + hid, r"\Enum\ACPI" + "\\" + hid + r"\0"):
        o.append(P + k + "]")
        if k.endswith(r"\0"):
            o.append('"Service"="%s"' % service); o.append('"ClassGUID"="%s"' % guid); o.append('"Class"="%s"' % cls)
            o.append('"ConfigFlags"=dword:00000000'); o.append('"HardwareID"=' + multi("ACPI\\" + hid, "*" + hid))
        o.append("")
enum("SMSG0001", "{4D36E97B-E325-11CE-B511-08002BE2CFB6}", "SCSIAdapter", "ufsexy")
enum("SMSG0002", "{4D36E97D-E325-11CE-B511-08002BE2CFB6}", "System", "s7keys")
open(sys.argv[1], "w", newline="\n").write("\n".join(o) + "\n")
