import struct, io
from PIL import Image
def dds(w,h,data,fourcc=b'DXT5'):
    hdr=struct.pack('<4sIIIIIII44xII4s20xI16x',b'DDS ',124,0x1|0x2|0x4|0x1000|0x80000,h,w,len(data),0,1,32,0x4,fourcc,0x1000)
    return Image.open(io.BytesIO(hdr+data))
