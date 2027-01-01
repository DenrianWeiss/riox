#define UNICODE
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include "../apps/notifications/windows.hpp"
#include <iostream>
int main(){
  using namespace notices;
  RoInitialize(RO_INIT_SINGLETHREADED);
  S fixture="Riox notification vault test";
  auto sealed=protect(fixture,true);
  if(sealed.empty()||sealed.find(fixture)!=S::npos||protect(sealed,false)!=fixture)return 2;
  sealed.back()^=1;
  if(!protect(sealed,false).empty())return 3;
  std::cout<<"Windows DPAPI round trip and integrity passed\n";
  auto l=listener();
  int status=0;
  if(l&&SUCCEEDED(l->status(&status)))std::cout<<"WinRT listener access status "<<status<<"\n";
  else std::cout<<"WinRT listener unavailable without registration\n";
  l.Reset();
  RoUninitialize();
}
