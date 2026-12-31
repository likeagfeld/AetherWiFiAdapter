"""one_rev.py IN OUT: the Door's file for a stranger's adapter: its header names 1.00 as the only chip revision, so that BlueRetro's updater (v1.8.3 and later:
bootloader_common_check_chip_validity, called by esp_ota_end) and its bootloader refuse it on any other chip. The closing SHA-256 is made anew"""
import hashlib, struct, sys
b = bytearray(open(sys.argv[1], "rb").read()); assert b[0] == 0xE9 and b[23] == 1 and hashlib.sha256(b[:-32]).digest() == b[-32:]
print("revisions before:", struct.unpack_from("<HH", b, 15)); struct.pack_into("<HH", b, 15, 100, 100); b[-32:] = hashlib.sha256(b[:-32]).digest(); open(sys.argv[2], "wb").write(b); print("now 1.00 only,", len(b), "bytes,", hashlib.sha256(b).hexdigest())
