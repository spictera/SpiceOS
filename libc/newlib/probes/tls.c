/* Compile support alone does not prove that Exec installs per-task TLS. */
_Thread_local int spiceos_runtime_thread_error;
int *spiceos_runtime_tls_probe(void) { return &spiceos_runtime_thread_error; }
