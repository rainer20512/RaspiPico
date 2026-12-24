/* Host test replacement for common/include/system/util.h */
#ifndef _UTIL_H_
#define _UTIL_H_
#include <stddef.h>
void *my_malloc(size_t bytes);
void *my_free(void *ptr);
#endif /* _UTIL_H_ */
