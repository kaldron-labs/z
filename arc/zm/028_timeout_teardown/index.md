# Timeout teardown

[`ZmTimeout`](../../../zm/src/ZmTimeout.hh) pins expiry and stop completion
to one scheduler worker. Starting, resetting, or stopping disarms the timer
and advances its generation. A queued expiry checks that generation under
the timeout lock. A retry checks it again after calling user code, which can
stop or restart the timer.

The owner can destroy the timeout in the completion passed to `stop(done)`.
The completion runs after earlier expiry callbacks on the worker and any
in-progress explicit `work()` call. The owner keeps the scheduler running
and prevents further starts and resets during teardown.

[`ZmTimeoutTest`](../../../zm/test/ZmTimeoutTest.cc) checks queue order across
restart and reset, worker selection, stopping from a retry, and destruction
in the stop completion.

The Clang debug and AddressSanitizer runs passed, including 30 consecutive
ASan runs of the timeout test. Memcheck reported zero lost bytes and repeated
the existing futex timeout diagnostic in [the ring blocker](../../../zm/src/ZmRing.cc).
