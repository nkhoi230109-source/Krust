#include <stdarg.h>
#include <stdio.h>
typedef struct { long a, b, c; } Big;
typedef struct { double a, b; } Pair;
typedef struct { char a, b, c; } Tiny;
void take(int n, ...)
{
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < 4; i++)
    {
        int k = va_arg(ap, int);
        printf("%d ", k);
    }
    Big b = va_arg(ap, Big);
    Pair p = va_arg(ap, Pair);
    Tiny t = va_arg(ap, Tiny);
    int z = va_arg(ap, int);
    printf("| %ld %ld %ld | %g %g | %d %d %d | %d\n", b.a, b.b, b.c, p.a, p.b, t.a, t.b, t.c, z);
    va_end(ap);
}
