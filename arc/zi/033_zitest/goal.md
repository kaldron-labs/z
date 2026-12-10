`ZiTestResidue` is wrongly named and overcomplicated:
1. rename `ZiTestResidue` to `ZiTest`
2. fix the usage:
  ```
  ZiTestResidue::init("ZdfTest");
  ZiLog::init("zdftest");
  ZiLog::level(0);
  ZiTestResidue::setLogSink();
  ```
  should simply be:
  ```
  ZiTest::init("ZdfTest");
  ```
  Note: `"zdftest"` is an incorrect holdover
3. fix the implementation:
  inside `ZiTest::init(ZuCSpan name)`: (**not** `const char *testName`)
  ```
  ZiLog::init(name);
  ZiLog::level(0);
  ...
  ZiLog::sink(ZiLog::fileSink(...));
  ...
  ```
4. `ZiTest` should **not** attempt to organize temporary directories for logging under `Z_LOGDIR`, age log files, etc.
  - redirecting stderr is the responsibility of the caller
  - `make test` uses `zprove` and redirects stderr to the right place for `zu`, `zm`, `zt`, `ze`, `zf` - it should do the same for all modules
  - since all logs will go into the `logs` directory and be aged under the control of `make test`/`make itest`, there is no longer any need for residue clearance in `ZiTest.{hh,cc}` (renamed from `ZiTestResidue`)
    - the user can `make clean` to clean up `logs`
  - deleting this unnecessary complexity should eliminate much of the code in `ZiTest.cc` (renamed from `ZiTestResidue.cc`)
5. propagate to all dependents of `ZiTestResidue`
