import ctypes as C
import sys

library = C.CDLL(sys.argv[1])
validate = library.validate_usb_write_host
validate.restype = C.c_int
failure = validate()
if failure:
    raise SystemExit(f"USB write host model assertion failed at C line {failure}")
print("PASS: host-only USB write builders, authorization, transaction ordering, BOT fault injection and uncertain-outcome fencing.")
