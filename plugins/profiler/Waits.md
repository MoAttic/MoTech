# Waits for another thread

The linker sends every lock, condition, semaphore and join of the program to the [profiler plugin](README.md), as it does for the allocator. No game marks one.

- A lock that is free costs one try and is only counted.
- A lock that is held opens a zone with the owner `sync`, such as `Mutex Wait`, in the tree of the thread that waits. Its time is taken out of the work of the frame.
- The thread that gives the lock back leaves its number and the time. The wait then ends in a `Handoff` span that names both threads, and the trace draws an arrow between them.

`calls.txt` lists the locks by the time that threads waited for them, with the name of the variable:

```
Waits for another thread, 48211 locks were free
     wait ms   longest ms        waits     handoffs   handoff ms  what
     412.118       31.002          960          951        4.120  Mutex Wait g_world_lock
```

`handoff ms` is the time from the thread that gave the lock back to the one that went on. A long wait with a short handoff names a lock that is held too long. A long handoff names a system that wakes threads late.

## What it hears

It hears `pthread` mutexes, conditions, read write locks and joins, semaphores and the threads of C. `std::mutex` is one of these. `std::condition_variable` and `std::thread::join` call from inside the C++ library, so a game links that statically to have them too.

A lock that is an atomic of the game is invisible, so mark its wait as a zone with `MOTECH_PROFILE_WAIT`. The renderers mark `Picture Swap`, `Fence Wait` and `Readback Wait` this way.

A queue without a lock marks both ends of a handoff with the address of the job:

```c
MOTECH_PROFILE_SEND(job); /* before the other thread can see it */
MOTECH_PROFILE_TAKE("Job Take", MOTECH_PROFILE_TAG_GAME, job);
```

No hook of a call, a zone or a wait takes a lock: a thread that the system stops inside one stops no other, which `test_locks` proves. The heap audit is no such hook. It holds a short lock for a part of its table.
