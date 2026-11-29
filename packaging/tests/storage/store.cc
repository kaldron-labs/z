#include Z_STORE_HEADER

int main()
{
  ZmRef<Zdb_::Store> store{ZdbStore()};
  return store ? 0 : 1;
}
