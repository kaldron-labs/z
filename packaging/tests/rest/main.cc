#include <zlib/Zrest.hh>

int main()
{
  char path[] = "/api/ping?format=json";
  ZuBSpan root;
  ZuSpan<uint8_t> suffix;
  if (!Zrest::splitRoot({reinterpret_cast<uint8_t *>(path), sizeof(path) - 1},
      root, suffix))
    return 1;
  return root == ZuBSpan{"api"} && suffix == ZuBSpan{"/ping?format=json"} ? 0 : 1;
}
