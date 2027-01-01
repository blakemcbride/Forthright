def build(n):
    parts = []
    for i in range(n):
        parts.append("item " + str(i))
    return ",".join(parts)

t = 0
for k in range(10):
    t += len(build(200000))
print(t)
