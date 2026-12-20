#include <stdio.h>
#include "as.h"
Bignum
natof(s)
	char *s;
{
	return as_atoi(s);
}
