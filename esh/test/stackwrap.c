/* Unix esh with a stack limit like the board's (ESH_STACK_MAX bytes, as
 * esh_main.c sets it: the task's stack minus 4 kB), for stack.sh */
#include <stdlib.h>
struct sh_ctx; struct sh_stream;
struct sh_ctx *__real_sh_new(struct sh_stream *s);
void sh_set_stack(struct sh_ctx *c, unsigned long bytes);
struct sh_ctx *__wrap_sh_new(struct sh_stream *s)
{
	struct sh_ctx *c = __real_sh_new(s);
	char *v = getenv("ESH_STACK_MAX");
	if (c && v)
		sh_set_stack(c, strtoul(v, NULL, 0));
	return c;
}
