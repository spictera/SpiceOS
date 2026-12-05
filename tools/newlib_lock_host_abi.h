#ifndef SPICEOS_NEWLIB_LOCK_HOST_ABI_H
#define SPICEOS_NEWLIB_LOCK_HOST_ABI_H
/* Same opaque ABI as candidate sys/lock.h; no host libc interposition. */
typedef struct __lock *_LOCK_T;
void __retarget_lock_init(_LOCK_T *);
void __retarget_lock_init_recursive(_LOCK_T *);
void __retarget_lock_acquire(_LOCK_T);
void __retarget_lock_acquire_recursive(_LOCK_T);
int __retarget_lock_try_acquire(_LOCK_T);
int __retarget_lock_try_acquire_recursive(_LOCK_T);
void __retarget_lock_release(_LOCK_T);
void __retarget_lock_release_recursive(_LOCK_T);
void __retarget_lock_close(_LOCK_T);
void __retarget_lock_close_recursive(_LOCK_T);
#endif
