from lib import g, json, struct


def load(name):
    g.src = g.P("sculpt/tmp_backups_batch4/hyper_" + name + ".glb")
    data = g.src.read_bytes()
    n = struct.unpack_from("<I", data, 12)[0]
    g.j = json.loads(data[20 : 20 + n])
    g.b = bytearray(data[28 + n :])
    return g.j
