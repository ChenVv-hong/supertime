# supertime

`supertime` is a small header-only C++ timer for collecting timing statistics across threads and exporting them as CSV.

It is designed to be easy to drop into a project: include one `.hpp` file, use only the C++ standard library, and keep all timing data in one place.

## Features

- Header-only: just include `timer.hpp`
- Cross-platform: uses only the C++ standard library
- C++11 compatible
- Manual `start` / `stop` timing
- RAII timing with `ScopedTimer`
- Thread-aware aggregation by `thread_id + key`
- Optional default global timer for collecting timings from different call sites
- CSV output to any `std::ostream` or to a file

## Quick Start

```cpp
#include "timer.hpp"

#include <chrono>
#include <iostream>
#include <thread>

int main()
{
    supertime::Timer timer;

    timer.start("manual_work");
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    timer.stop("manual_work");

    {
        supertime::ScopedTimer scoped(timer, "scoped_work");
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    timer.write_csv(std::cout);
    return 0;
}
```

Example output:

```csv
thread_id,key,count,total_ns,min_ns,max_ns,avg_ns,total_ms,avg_ms
12345,manual_work,1,5100000,5100000,5100000,5100000,5.1,5.1
12345,scoped_work,1,10100000,10100000,10100000,10100000,10.1,10.1
```

## Installation

Copy `timer.hpp` into your project and include it:

```cpp
#include "timer.hpp"
```

No library target is required because the implementation is header-only.

If the header is placed in another directory, add that directory to your include path. With CMake:

```cmake
target_include_directories(your_target PRIVATE path/to/supertime)
```

## Manual Timing

```cpp
supertime::Timer timer;

timer.start("load_data");
// code to measure
timer.stop("load_data");
```

`start` and `stop` must use the same key. A completed measurement is aggregated into the record for the current thread and key.

`stop` returns `true` when a matching active measurement exists, and `false` when the key was not started on the current thread.

```cpp
if (!timer.stop("load_data")) {
    // no active measurement for this thread/key
}
```

## RAII Timing

`ScopedTimer` starts timing in its constructor and stops in its destructor.

```cpp
void run_task(supertime::Timer& timer)
{
    supertime::ScopedTimer scoped(timer, "run_task");
    // code to measure
}
```

You can stop a scoped timer early:

```cpp
supertime::ScopedTimer scoped(timer, "step");
// measured work
scoped.stop();
// not measured
```

## Default Timer

For code paths where passing a `Timer&` is inconvenient, use the default timer:

```cpp
supertime::default_timer().start("work");
// code to measure
supertime::default_timer().stop("work");

supertime::default_timer().write_csv(std::cout);
```

The default timer is a function-local static object. The public API does not require users to structure their code around a singleton, but it still allows timings from different call sites to be collected together.

`ScopedTimer` can also use the default timer directly:

```cpp
void run_task()
{
    supertime::ScopedTimer scoped("run_task");
    // code to measure
}
```

## Threading Model

Each record is grouped by:

```text
thread_id + key
```

The same key used on different threads produces separate CSV rows. Shared state is protected by `std::mutex`, so `start`, `stop`, `reset`, and CSV output can be called from multiple threads.

If the same thread calls `start` twice for the same key without calling `stop`, the later `start` overwrites the previous start time.

## CSV Output

Write to a stream:

```cpp
timer.write_csv(std::cout);
```

Write to a file:

```cpp
if (!timer.write_csv_file("timer.csv")) {
    // open or write failed
}
```

CSV columns:

```csv
thread_id,key,count,total_ns,min_ns,max_ns,avg_ns,total_ms,avg_ms
```

| Column | Description |
| --- | --- |
| `thread_id` | Current `std::thread::id` converted to string |
| `key` | User-provided timing key |
| `count` | Number of completed measurements |
| `total_ns` | Total elapsed time in nanoseconds |
| `min_ns` | Minimum elapsed time in nanoseconds |
| `max_ns` | Maximum elapsed time in nanoseconds |
| `avg_ns` | Average elapsed time in nanoseconds |
| `total_ms` | Total elapsed time in milliseconds |
| `avg_ms` | Average elapsed time in milliseconds |

## Build And Test

This repository includes a small test executable in `test.cpp`.

```sh
cmake -S . -B cmake-build-debug
cmake --build cmake-build-debug
```

Run the test executable:

```sh
./cmake-build-debug/test
```

On Windows:

```powershell
.\cmake-build-debug\test.exe
```

The test covers manual timing, RAII timing, default timer usage, CSV file output, repeated measurements, and multi-threaded aggregation.

## License

No license has been selected yet. Add one before publishing this repository publicly.
