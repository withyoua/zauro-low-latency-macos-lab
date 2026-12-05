"""Isolated 0.4.1 experiment. Shortened center spectral analysis changes the sound.
Original 4,096-point transform; 256-sample analysis, no unfinished frame reuse.
Fixed modes use the PCM-verified immediate path. No installation or code signing.
Use only with local, exact release input. For off-device comparisons only.
"""
import argparse, hashlib, pathlib
TABLES = {
    'f4d479246e43f2acaf1f34222dade7f90bb493440f50e45ff4ce75c59b8fdb26': ('070aaa0dd660487163f9a88f791fcff1ba89bb729ed290b788f346f832ff61c4', [
        (0x3203ae, "0e", "01"),
        (0x3203b6, "02", "00"),
        (0x3203c1, "02", "00"),
        (0x3204b7, "0e", "01"),
        (0x3219ec, "ff0f", "0000"),
        (0x321a11, "ff0f", "0000"),
        (0x321a3d, "ff0f", "0000"),
        (0x3221bf, "ff0f", "0000"),
        (0x3222cb, "0f94c1", "30c990"),
        (0x3228ec, "0e", "01"),
        (0x322904, "0e", "01"),
        (0x3335e0, "b8ff0f0000c3cccccccccccccccccccc", "488b010fb64014f7d82500000000c390"),
        (0x335448, "8d4dff03c8", "8bcd909090"),
        (0x335489, "0001", "0100"),
        (0x337380, "02", "00"),
        (0x337388, "02", "00"),
        (0x338662, "01", "00"),
    ]),
    '4364a586e98feb04dc98d1998993ed223f0efed0e6f231972fd57a9aa8e27a4a': ('51ce49cee71b78b4181e398567e107a0283c029bf72826c06c78a7de9a9ee23a', [
        (0x696b4a, "429f1700", "72621a01"),
        (0x696fa0, "554889e5b8ff0f00005dc30f1f440000", "488b070fb64014f7d82500000000c390"),
        (0x69de04, "8d0c3841ffc9458d14384181c2fe1f00004585c9450f49d14181e200e0ffff4529d1", "89c19090909090909090909090909090909090909090909090909090909090909090"),
        (0x69de4f, "01", "00"),
        (0x69deba, "0001", "0100"),
        (0x69dec1, "ff", "00"),
        (0x69dee6, "0001", "0100"),
        (0x69def7, "ffc6", "9090"),
        (0x69df68, "0001", "0100"),
        (0x69df6f, "ff", "00"),
        (0x69df86, "0001", "0100"),
        (0x6a99ef, "ff0f", "0000"),
        (0x6a9aed, "ff0f", "0000"),
        (0x6aa34a, "ff0f", "0000"),
        (0x6aa43a, "83f001", "31c090"),
        (0x6aabeb, "615f1600", "c1211901"),
        (0x6aabf7, "02", "00"),
        (0x6aac7a, "0e", "01"),
        (0x6aad05, "0e", "01"),
        (0x6aad2b, "0e", "01"),
        (0x183cdb0, "00", "01"),
        (0x21fa38c, "480b00d000d5c0", "c88c00900069c2"),
        (0x21fa5b8, "e0ff8152", "f2604614"),
        (0x2200550, "b101100b31060051", "f1030d2a1f2003d5"),
        (0x220058d, "05", "01"),
        (0x22005f9, "0104", "0500"),
        (0x220061d, "05", "01"),
        (0x2200681, "0104", "0500"),
        (0x220ad1c, "e9ff81", "090080"),
        (0x220ae8c, "009141fd607209fd", "080180d2687209f9"),
        (0x220b560, "e9ff81", "090080"),
        (0x220b62d, "02290a", "031f2a"),
        (0x220bcc0, "c80a00b000f1c0", "288c00f0006dc2"),
        (0x220bccc, "880500b0003d42fd004001fc", "08008052080800b9084001f8"),
        (0x220bd3c, "c201", "2200"),
        (0x220bda0, "d601", "3600"),
        (0x220bdb4, "c201", "2200"),
        (0x3392980, "0000000000000000000000000000000000000000", "080040f90851403900008052007d001bc0035fd6"),
        (0x33929b0, "00", "01"),
    ]),
}
def make(original):
    source_hash = hashlib.sha256(original).hexdigest()
    if source_hash not in TABLES:
        raise ValueError('Unknown original 0.4.1 executable')
    expected_hash, changes = TABLES[source_hash]
    result = bytearray(original)
    for offset, old_hex, new_hex in changes:
        old, new = bytes.fromhex(old_hex), bytes.fromhex(new_hex)
        if result[offset:offset+len(old)] != old or len(old) != len(new):
            raise ValueError(f'Unexpected input at {offset:x}')
        result[offset:offset+len(old)] = new
    if hashlib.sha256(result).hexdigest() != expected_hash:
        raise ValueError('Unexpected result digest')
    return result

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('original', type=pathlib.Path)
    parser.add_argument('output', type=pathlib.Path)
    args = parser.parse_args()
    if args.output.resolve() == args.original.resolve():
        raise ValueError('Specify an independent output')
    data = make(args.original.read_bytes())
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    print(hashlib.sha256(data).hexdigest(), args.output)
