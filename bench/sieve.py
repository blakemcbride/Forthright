def sieve(n):
    flags = [1] * n
    count = 0
    for i in range(2, n):
        if flags[i] == 1:
            count += 1
            for j in range(i * i, n, i):
                flags[j] = 0
    return count

for k in range(5):
    r = sieve(2000000)
print(r)
