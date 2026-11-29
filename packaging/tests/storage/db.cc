#include <zlib/ZdbTypes.hh>

int main()
{
  return ZuCSpan{Zdb_::RowState::name(Zdb_::RowState::Update)} == "Update" ? 0 : 1;
}
