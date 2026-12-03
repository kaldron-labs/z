# array vector comparison


## Sessions

- [2026-11-12 18-03-43](../../../transcripts/rollout-2026-11-12T18-03-43-01a1d0ee-09a7-7080-9443-5b8f3a6f5e3a.jsonl) — Map ZtArray methods to std::vector. For a `std::vector<T> v`: | `ZtArray` | `std::vector` equivalent | |---|---| | `a.push(x)` | `v.push_back(x)` | | `a.pop()` | `auto x = std::move(v.back()); v.pop_back();` | | `a.unshift(x)` | `v.insert(v.begin(), x)` | | `a.shift()` | `auto x = std::move(v.front());… | `ZtArray` | `std::vector<T> v` equivalent | |---|---| | `a.push(x)` | `v.push_back(x)` | | `a.push()` | No exact equivalent; `v.emplace_back(args...)` constructs at the back | | `a.pop()` | `auto x = std::move(v.back()); v.pop_back();` | | `a.unshift(x)` | `v.insert(v.begin(), x)` | | `a.unshift()` | No exact equivalent;…
