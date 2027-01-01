def point(cr, ci):
    x, y, n = 0.0, 0.0, 0
    while n < 200:
        if x * x + y * y > 4.0:
            return n
        t = x * x - y * y + cr
        y = 2.0 * x * y + ci
        x = t
        n += 1
    return n

def mandel(size):
    sum = 0
    for row in range(size):
        for col in range(size):
            sum += point(col * 3.0 / size - 2.0, row * 2.0 / size - 1.0)
    return sum

print(mandel(800))
