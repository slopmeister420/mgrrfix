import numpy as np
from pe import *
_arr = np.frombuffer(TEXT, dtype=np.uint8)
_n = len(TEXT) - 5
_b = _arr.astype(np.int64)
_v = (_b[1:_n+1] | (_b[2:_n+2] << 8) | (_b[3:_n+3] << 16) | (_b[4:_n+4] << 24))
_v = np.where(_v >= 2**31, _v - 2**32, _v)
_dest = TEXT_VA + np.arange(_n) + 5 + _v
_isc = (_arr[:_n] == 0xE8) | (_arr[:_n] == 0xE9)
def calls(t):
    return [TEXT_VA + int(i) for i in np.nonzero((_dest == t) & _isc)[0]]
