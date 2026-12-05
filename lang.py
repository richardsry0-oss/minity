import json
objs = {}

def run(line):
    p = line.split()
    if not p:
        return
    cmd, a = p[0], p[1:]
    if cmd == "make":
        objs[a[0]] = {"type": a[1], "pos": [0, 0, 0], "color": "white"}
    elif cmd == "move":
        for i in range(3):
            objs[a[0]]["pos"][i] += float(a[i + 1])
    elif cmd == "color":
        objs[a[0]]["color"] = a[1]
    else:
        print("unknown:", cmd)

for line in open("game.txt"):
    run(line)
json.dump(objs, open("scene.json", "w"))
