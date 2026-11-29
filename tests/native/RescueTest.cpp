#include "Rescue.hpp"
#include "../../native/launcher/src/RuntimeIdentity.hpp"
#include <cassert>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>
int main(){
  const char *tempDirectory=std::getenv("TMPDIR");
  auto folder=std::string(tempDirectory?tempDirectory:"/tmp")+"/penchat-rescue-XXXXXX";
  assert(mkdtemp(&folder[0]));const auto root=folder;
  auto write=[](const std::string &path,const std::string &value){std::ofstream out(path,std::ios::binary);out<<value;};
  write(root+"/model","RK3562 Y07");write(root+"/screen",R"({"screen":{"width":568,"height":1210,"direction":180}})");
  auto e=penchat::rescue::environment(root,root+"/model",root+"/screen");assert(e["platform"]=="rk3562"&&!e["compatible"].get<bool>()&&e["screen"]["width"]==568);
  write(root+"/model","CV1826 Plum");write(root+"/screen",R"({"screen":{"width":260,"height":640,"direction":270}})");
  e=penchat::rescue::environment(root,root+"/model",root+"/screen");assert(e["platform"]=="cv1826-s"&&e["screen"]["width"]==640&&e["screen"]["height"]==260);
  for(const auto &board:{"Cvitek Cv1826 for AnotherBoard V1","Vendor CV182X reference","Sophgo cv1835 board"}){
    write(root+"/model",board);auto generic=penchat::rescue::environment(root,root+"/model",root+"/screen");assert(generic["platform"]=="cv1826-s"&&generic["hardware_family"]=="cvi");assert(generic["screen"]["width"]==640);assert(generic["catalog_compatible"].get<bool>()==(sizeof(void*)==4));
    if(sizeof(void*)!=4)assert(generic["failure"]=="unsupported_host_abi");
  }
  write(root+"/model","unknown");e=penchat::rescue::environment(root,root+"/model",root+"/screen");assert(e["platform"]==""&&!e["compatible"].get<bool>());
  std::string elf(64,'\0');elf.replace(0,4,"\177ELF");elf[4]=2;elf[5]=1;elf[18]=char(183);write(root+"/elf",elf);
  penchat::rescue::verifyElf(root+"/elf","rk3562");bool rejected=false;try{penchat::rescue::verifyElf(root+"/elf","cv1826-s");}catch(...){rejected=true;}assert(rejected);
  mkdir((root+"/assets").c_str(),0700);mkdir((root+"/assets/bin").c_str(),0700);mkdir((root+"/assets/rescue").c_str(),0700);
  write(root+"/model","RK3562 Y07 board");write(root+"/screen",R"({"screen":{"width":568,"height":1210,"direction":180}})");
  write(root+"/assets/rescue/payload.json",R"({"platform":"rk3562","abi_bits":64})");
  e=penchat::rescue::environment(root,root+"/model",root+"/screen");assert(e["failure"]=="native_elf");
  write(root+"/assets/bin/penchat-lvgl",elf);
  e=penchat::rescue::environment(root,root+"/model",root+"/screen");assert(e["compatible"].get<bool>()==(sizeof(void*)==8));
  // A missing model cannot hide the other independently readable property.
  const auto primary=root+"/primary", fallback=root+"/fallback";
  assert(mkdir(primary.c_str(),0700)==0 && mkdir(fallback.c_str(),0700)==0);
  const auto probe=[&](){return penchat::rescue::environment(root,primary+"/model",root+"/screen",fallback);};
  const char rkList[]="vendor,p5\0rockchip,rk3562\0";
  write(primary+"/compatible",std::string(rkList,sizeof(rkList)-1));
  auto rk=probe();
  assert(rk["compatible"]==true && rk["device_tree"]["source"]=="proc");
  assert(rk["device_tree"]["proc"]["model"]["errno"]==ENOENT);

  write(primary+"/compatible",std::string(4097,'z'));
  write(fallback+"/compatible",std::string(rkList,sizeof(rkList)-1));
  rk=probe();
  assert(rk["compatible"]==true && rk["device_tree"]["source"]=="sysfs");
  assert(rk["device_tree"]["proc"]["compatible"]["status"]=="too_large");
  assert(rk["device_tree"]["sysfs"]["compatible"]["values"]==
    penchat::Json::array({"vendor,p5","rockchip,rk3562"}));

  const char p5List[]="rockchip,rk3566-almond-v2\0rockchip,rk3566\0";
  write(primary+"/compatible",std::string(p5List,sizeof(p5List)-1));
  write(primary+"/model","Rockchip RK3566 Youdao Almond V2 Board");
  write(fallback+"/compatible",std::string(p5List,sizeof(p5List)-1));
  auto p5=probe();
  assert(p5["compatible"]==true && p5["platform"]=="rk3562" && p5["soc"]=="rk3566");
  assert(p5["device_tree"]["source"]=="proc" && p5["device_tree"]["sysfs"]["model"]["status"]=="open_failed");
  assert(p5["device_tree"]["sysfs"]["compatible"]["status"]=="read");
  write(primary+"/compatible","rockchip,rk3588s");
  write(fallback+"/compatible","rockchip,rk3588s");
  auto newer=probe();
  assert(newer["compatible"]==true && newer["soc"]=="rk3588s");
  write(primary+"/compatible","rockchip,reference-board");
  write(primary+"/model","Rockchip Reference Board");
  unlink((fallback+"/compatible").c_str());
  auto familyOnly=probe();
  assert(familyOnly["compatible"]==true && familyOnly["soc"]=="");
  write(primary+"/compatible","unrelated,rockchip");
  write(primary+"/model","Vendor RK35660 Fake");
  assert(probe()["failure"]=="unsupported_hardware");
  write(primary+"/compatible","rockchip,rk3399");
  write(primary+"/model","Rockchip RK3399 Reference Board");
  write(fallback+"/compatible","cvitek,cv1826");
  auto ambiguous=probe();
  assert(ambiguous["failure"]=="unsupported_hardware" && ambiguous["hardware_family"]=="ambiguous");
  assert(ambiguous["device_tree"]["source"]=="conflict");

  write(primary+"/model","P5 MBE0123456789");
  write(primary+"/compatible",std::string(2,'\0'));
  write(fallback+"/compatible","vendor,p5-unknown");
  auto unknown=probe();
  assert(unknown["failure"]=="unsupported_hardware" && unknown["device_tree"]["source"]=="none");
  assert(unknown["device_tree"]["proc"]["model"]["values"]==penchat::Json::array({"P5 [redacted]"}));
  assert(unknown["device_tree"]["proc"]["compatible"]["status"]=="empty");
  assert(unknown["device_tree"]["sysfs"]["compatible"]["values"]==penchat::Json::array({"vendor,p5-unknown"}));
  for(const auto &dir:{primary,fallback}) {
    unlink((dir+"/model").c_str());unlink((dir+"/compatible").c_str());rmdir(dir.c_str());
  }
  elf[4]=1;elf[18]=40;write(root+"/assets/bin/penchat-lvgl",elf);
  e=penchat::rescue::environment(root,root+"/model",root+"/screen");assert(!e["compatible"].get<bool>());
  write(root+"/assets/rescue/payload.json",R"({"platform":7})");
  e=penchat::rescue::environment(root,root+"/model",root+"/screen");assert(e["failure"]=="payload_metadata");
  write(root+"/assets/rescue/payload.json",R"({"platform":"cv1826-s","abi_bits":32})");
  e=penchat::rescue::environment(root,root+"/model",root+"/screen");assert(e["failure"]=="architecture_mismatch");assert(e["catalog_compatible"].get<bool>()==(sizeof(void*)==8));
  unlink((root+"/assets/bin/penchat-lvgl").c_str());unlink((root+"/assets/rescue/payload.json").c_str());
  rmdir((root+"/assets/bin").c_str());rmdir((root+"/assets/rescue").c_str());rmdir((root+"/assets").c_str());
  auto executable=elf;executable[4]=2;executable[18]=char(183);executable[6]=1;executable[16]=2;
  write(root+"/runtime",executable);assert(penchat::runtimeExecutableMatches((root+"/runtime").c_str(),64,183));
  assert(!penchat::runtimeExecutableMatches((root+"/runtime").c_str(),32,40));
  executable[4]=1;executable[18]=40;executable[37]=4;write(root+"/runtime",executable);
  assert(penchat::runtimeExecutableMatches((root+"/runtime").c_str(),32,40));
  assert(!penchat::runtimeExecutableMatches((root+"/runtime").c_str(),64,183));
  unlink((root+"/runtime").c_str());symlink((root+"/elf").c_str(),(root+"/runtime").c_str());
  assert(!penchat::runtimeExecutableMatches((root+"/runtime").c_str(),64,183));unlink((root+"/runtime").c_str());
  assert(penchat::rescue::schema(root)==-1&&!penchat::rescue::nativeAlive(root));
  assert(penchat::rescue::installationFlags(PENCHAT_VERSION,"")==0);
  assert(penchat::rescue::installationFlags("9.0.0","")==0);
  assert(penchat::rescue::installationFlags("0.3.2","2baaeac4c3cd6d6b990a5694431a367d8946d6ce7631a6929e92de5d64f0f4f4")==0x4000);
  assert(penchat::rescue::installationFlags("0.3.2","91e23dcef405d849e17757656cd2603ecc21cc9d20437bf38937c6b13b664a58")==0x4000);
  assert(penchat::rescue::installationFlags("0.3.2","5a1017889987de01315d685b28fb832e197359aad48b2e7b9b585eb8f3995e26")==0x4000);
  assert(penchat::rescue::installationFlags("0.3.2","11e46687d3c7301d3049d02d84144ee37e5a9994ca5ec1e9f5eaf278db92519b")==0);
  rejected=false;try{penchat::rescue::installationFlags("0.3.2",std::string(64,'0'));}catch(...){rejected=true;}assert(rejected);
  for(auto file:{"model","screen","elf"})unlink((root+"/"+file).c_str());rmdir(root.c_str());
  std::cout<<"RESCUE_ENVIRONMENT_GEOMETRY_AND_WRONG_ABI_REJECTION_OK\n";
}
