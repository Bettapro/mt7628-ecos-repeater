/* Host test for cpuload_avg (cli/cmd_cpuload.c): the 1, 5 and 15 minute load averages are the
 * plain mean until their window is full, then decay as before. The constants and the function
 * are cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

typedef uint64_t cyg_uint64;

/* IMPLEMENTATION */

#define X(permille)	((unsigned long)(permille) << LA_SHIFT)

static unsigned long avg[3];
static unsigned int avg_n;
static const unsigned int e[3] = { LA_EXP_1, LA_EXP_5, LA_EXP_15 };

/* one second, as cpuload_tick does it */
static void second(unsigned int permille)
{
	int i;

	if (avg_n < LA_ONE)
		avg_n++;
	for (i = 0; i < 3; i++)
		avg[i] = cpuload_avg(avg[i], X(permille), avg_n, e[i]);
}

static unsigned int permille(int i)
{
	return (unsigned int)((avg[i] + LA_ONE / 2) >> LA_SHIFT);
}

/* the decay alone, as before */
static unsigned long decay(unsigned long old, unsigned long x, unsigned int w)
{
	return (unsigned long)(((cyg_uint64)old * w + (cyg_uint64)x * (LA_ONE - w)) >> LA_SHIFT);
}

int main(void)
{
	unsigned int n;
	int i;

	/* the start: one second at 100%, then 1% */
	second(1000);
	for (i = 0; i < 3; i++)
		assert(permille(i) == 1000);
	for (n = 2; n <= 90; n++)
		second(10);
	/* 90 s: the 5 and 15 minute figures are the mean, (1000 + 89 * 10) / 90 = 21 per mille */
	assert(permille(1) == 21 && permille(2) == 21);
	assert(permille(0) >= 10 && permille(0) <= 21);	/* 1 minute: full, decaying */
	for (; n <= 3600; n++)
		second(10);
	assert(avg_n == LA_ONE);
	for (i = 0; i < 3; i++)
		assert(permille(i) >= 9 && permille(i) <= 11);

	/* full window: same figures as before, from the second where 1/n is not larger */
	for (i = 0; i < 3; i++) {
		unsigned int first = (LA_ONE + LA_ONE - e[i] - 1) / (LA_ONE - e[i]);	/* n * w >= 1 */
		assert(cpuload_avg(X(700), X(100), first, e[i]) == decay(X(700), X(100), e[i]));
		assert(cpuload_avg(X(700), X(100), LA_ONE, e[i]) == decay(X(700), X(100), e[i]));
		assert(cpuload_avg(X(700), X(100), first - 1, e[i]) != decay(X(700), X(100), e[i]));
	}
	/* no overflow at the largest values */
	for (n = 1; n <= LA_ONE; n++)
		assert(cpuload_avg(X(1000), X(1000), n, LA_EXP_15) == X(1000));
	puts("PASS: CPU load averages are the plain mean until the window is full");
	return 0;
}
