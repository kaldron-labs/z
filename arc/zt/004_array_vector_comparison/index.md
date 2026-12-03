# array vector comparison


## Sessions

- **2026-11-12 18:03:43** — Map ZtArray methods to std::vector. For a `std::vector<T> v`: | `ZtArray` | `std::vector` equivalent | |---|---| | `a.push(x)` | `v.push_back(x)` | | `a.pop()` | `auto x = std::move(v.back()); v.pop_back();` | | `a.unshift(x)` | `v.insert(v.begin(), x)` | | `a.shift()` | `auto x = std::move(v.front());… | `ZtArray` | `std::vector<T> v` equivalent | |---|---| | `a.push(x)` | `v.push_back(x)` | | `a.push()` | No exact equivalent; `v.emplace_back(args...)` constructs at the back | | `a.pop()` | `auto x = std::move(v.back()); v.pop_back();` | | `a.unshift(x)` | `v.insert(v.begin(), x)` | | `a.unshift()` | No exact equivalent;…
