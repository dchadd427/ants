import json, sys

m = json.load(open("swimmer22/poses.json"))[1]
a = sorted(
    sum(
        [
            json.load(open("swimmer22/" + sys.argv[1] + str(i) + ".json"))
            for i in range(6)
        ],
        [],
    )
)
print(a[0], len(a), sum(r[1] for r in a))
for key in [1, 2, 3]:
    r = (max if key == 1 else min)(a, key=lambda r: r[key])
    print(r, m[r[0]][:4])
print(
    [
        (x, max(r[1] for r in a if m[r[0]][0] == x))
        for x in dict.fromkeys(z[0] for z in m)
    ]
)
if sys.argv[1] == "fixed":
    assert not any(row[1] for row in a)
