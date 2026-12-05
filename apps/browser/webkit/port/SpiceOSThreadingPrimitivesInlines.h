#pragma once

#include <cerrno>
#include <limits>

namespace WTF {

inline Mutex::~Mutex()
{
	RELEASE_ASSERT(!pthread_mutex_destroy(&m_mutex));
}

inline void Mutex::lock()
{
	RELEASE_ASSERT(!pthread_mutex_lock(&m_mutex));
}

inline bool Mutex::tryLock()
{
	int status = pthread_mutex_trylock(&m_mutex);
	RELEASE_ASSERT(!status || status == EBUSY);
	return !status;
}

inline void Mutex::unlock()
{
	RELEASE_ASSERT(!pthread_mutex_unlock(&m_mutex));
}

inline ThreadCondition::~ThreadCondition()
{
	RELEASE_ASSERT(!pthread_cond_destroy(&m_condition));
}

inline void ThreadCondition::wait(Mutex& mutex)
{
	RELEASE_ASSERT(!pthread_cond_wait(&m_condition, &mutex.impl()));
}

inline bool ThreadCondition::timedWait(Mutex& mutex, WallTime absoluteTime)
{
	if (!(absoluteTime > WallTime::now()))
		return false;

	double rawSeconds = absoluteTime.secondsSinceEpoch().value();
	if (rawSeconds >= static_cast<double>(std::numeric_limits<time_t>::max())) {
		wait(mutex);
		return true;
	}

	time_t seconds = static_cast<time_t>(rawSeconds);
	timespec deadline { seconds, static_cast<long>((rawSeconds - seconds) * 1E9) };
	int status = pthread_cond_timedwait(&m_condition, &mutex.impl(), &deadline);
	RELEASE_ASSERT(!status || status == ETIMEDOUT);
	return !status;
}

inline void ThreadCondition::signal()
{
	RELEASE_ASSERT(!pthread_cond_signal(&m_condition));
}

inline void ThreadCondition::broadcast()
{
	RELEASE_ASSERT(!pthread_cond_broadcast(&m_condition));
}

} // namespace WTF
