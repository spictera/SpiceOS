#include <errno.h>
#include <pthread.h>

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t condition = PTHREAD_COND_INITIALIZER;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static pthread_key_t key;

static void initialize()
{
}

static void* worker(void* argument)
{
	if (pthread_once(&once, initialize) || pthread_setspecific(key, argument))
		return nullptr;
	return pthread_getspecific(key);
}

static void* detachedWorker(void*)
{
	return nullptr;
}

int main()
{
	pthread_attr_t attributes;
	pthread_t thread;
	int value = 0;
	void* result = nullptr;
	if (pthread_attr_init(&attributes) || pthread_attr_setstacksize(&attributes, 65536)
		|| pthread_key_create(&key, nullptr) || pthread_create(&thread, &attributes, worker, &value)
		|| pthread_attr_destroy(&attributes) || pthread_join(thread, &result)
		|| result != &value || pthread_key_delete(key))
		return 1;

	if (pthread_create(&thread, nullptr, detachedWorker, nullptr) || pthread_detach(thread))
		return 1;

	const timespec expired { };
	if (pthread_mutex_lock(&mutex) || pthread_cond_timedwait(&condition, &mutex, &expired) != ETIMEDOUT
		|| pthread_cond_signal(&condition) || pthread_cond_broadcast(&condition)
		|| pthread_mutex_unlock(&mutex))
		return 1;
	return pthread_cond_destroy(&condition) || pthread_mutex_destroy(&mutex);
}
