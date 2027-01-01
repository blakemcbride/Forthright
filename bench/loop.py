def loops(n):
    sum = 0
    for i in range(n):
        for j in range(n):
            sum = (sum + i * j) % 7
    return sum

print(loops(10000))
