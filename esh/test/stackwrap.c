/* Unix esh with a stack limit like the board's (ESH_STACK_MAX bytes, as
 * esh_main.c sets it: the task's stack minus 4 kB), for stack.sh */
#include <stdlib.h>
struct esh_ctx; struct esh_stream;
struct esh_ctx *__real_esh_new(struct esh_stream *s);
void esh_set_stack(struct esh_ctx *c, unsigned long bytes);
struct esh_ctx *__wrap_esh_new(struct esh_stream *s)
{
	struct esh_ctx *c = __real_esh_new(s);
	char *v = getenv("ESH_STACK_MAX");
	if (c && v)
		esh_set_stack(c, strtoul(v, NULL, 0));
	return c;
}
