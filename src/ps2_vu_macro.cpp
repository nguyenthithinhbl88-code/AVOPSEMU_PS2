#include "ps2_ee.hpp"
#include <sstream>
#include <stdexcept>
namespace ps2 {
namespace {
constexpr Register zero_vector{0,0x3f80000000000000ull};
uint32_t lane(Register v,unsigned n){return uint32_t((n<2?v.low:v.high)>>((n&1)*32));}
void lane(Register& v,unsigned n,uint32_t value){
 auto& half=n<2?v.low:v.high;const unsigned shift=(n&1)*32;
 half=(half&~(uint64_t(0xffffffffu)<<shift))|(uint64_t(value)<<shift);
}
std::runtime_error window_fault(uint32_t address){
 std::ostringstream o;o<<"VU0 indirect VU1 control window unsupported at 0x"<<std::hex<<address;
 return std::runtime_error(o.str());
}
}
void Ee::require_cop2_idle()const{
 if(!(cop0[12]&0x40000000u))throw std::runtime_error("EE COP2 unusable: Status.CU2 is clear");
 if(vu0_control[29]&1)throw std::runtime_error("VU0 macro interlock requires running microprogram scheduler, not implemented");
}
void Ee::validate_vu0_word(uint32_t address)const{
 if(!(address&0x4000))return;
 if(vu0_control[29]&0x100)throw std::runtime_error("VU0 indirect access to running VU1 requires synchronization, not implemented");
 const unsigned slot=(address&0x3ff)>>4;
 if(slot>=48&&(slot<52||slot>55))throw window_fault(address);
}
uint32_t Ee::vu0_read_word(uint32_t address){
 validate_vu0_word(address);vu_last_address=address;
 if(address&0x4000){
  vu1_window_reads++;const unsigned slot=(address&0x3ff)>>4,component=(address>>2)&3;
  if(slot<32)return lane(slot?vu1_vectors[slot]:zero_vector,component);
  if(slot>=52&&slot<=55)return component==0?vu1_scalar[slot-52]:0;
  return component==0&&slot!=32?vu1_integers[slot-32]:0;
 }
 vu0_data_reads++;uint32_t value=0;const unsigned at=address&0xffc;
 for(unsigned n=0;n<4;n++)value|=uint32_t(vu_memory[1][at+n])<<(n*8);
 return value;
}
void Ee::vu0_write_word(uint32_t address,uint32_t value){
 validate_vu0_word(address);vu_last_address=address;
 if(address&0x4000){
  vu1_window_writes++;const unsigned slot=(address&0x3ff)>>4,component=(address>>2)&3;
  if(slot<32){if(slot)lane(vu1_vectors[slot],component,value);}
  else if(slot>=52&&slot<=55){if(component==0)vu1_scalar[slot-52]=value;}
  else if(slot!=32&&component==0)vu1_integers[slot-32]=uint16_t(value);
  return;
 }
 vu0_data_writes++;const unsigned at=address&0xffc;
 for(unsigned n=0;n<4;n++)vu_memory[1][at+n]=uint8_t(value>>(n*8));
}
bool Ee::cop2_macro(uint32_t instruction){
 if(!(instruction&(1u<<25)))return false;
 const unsigned fn=instruction&63,ft=(instruction>>16)&31,fs=(instruction>>11)&31,fd=(instruction>>6)&31;
 const unsigned it=ft&15,is=fs&15,id=fd&15,mask=(instruction>>21)&15;
 const unsigned ext=(instruction&3)|((instruction>>4)&0x7c);
 const bool integer=fn==0x30||fn==0x31||fn==0x32||fn==0x34||fn==0x35;
 const bool extended=fn>=0x3c&&(ext==0x2f||ext==0x30||ext==0x31||(ext>=0x34&&ext<=0x37)||(ext>=0x3c&&ext<=0x3f));
 if(!integer&&!extended)return false;
 require_cop2_idle();
 const auto vi=[&](unsigned n){return n?uint16_t(vu0_control[n]):uint16_t(0);};
 const auto put_vi=[&](unsigned n,uint32_t value){if(n)vu0_control[n]=value&0xffff;};
 const auto vf=[&](unsigned n){return n?vu0_vectors[n]:zero_vector;};
 if(integer){
  const uint32_t a=vi(is),b=vi(it);
  switch(fn){
   case 0x30:put_vi(id,a+b);break;
   case 0x31:put_vi(id,a-b);break;
   case 0x32:put_vi(it,a+uint32_t(int(fd&15)-int(fd&16)));break;
   case 0x34:put_vi(id,a&b);break;
   case 0x35:put_vi(id,a|b);break;
  }
 }else if(ext==0x2f){ /* VNOP: consumes an instruction, not a fake VU launch. */ }
 else if(ext==0x30||ext==0x31){
  const auto source=vf(fs);auto result=vf(ft);
  for(unsigned n=0;n<4;n++)if(mask&(8u>>n))lane(result,n,lane(source,ext==0x31?(n+1)&3:n));
  if(ft)vu0_vectors[ft]=result;
 }else if(ext==0x3c){put_vi(it,lane(vf(fs),(instruction>>21)&3));}
 else if(ext==0x3d){
  auto result=vf(ft);const uint32_t value=uint32_t(int32_t(int16_t(vi(is))));
  for(unsigned n=0;n<4;n++)if(mask&(8u>>n))lane(result,n,value);
  if(ft)vu0_vectors[ft]=result;
 }else{
  const bool integer_memory=ext==0x3e||ext==0x3f;
  const bool load=ext==0x34||ext==0x36||ext==0x3e;
  const unsigned base_reg=(integer_memory||load)?is:it;
  uint16_t base=vi(base_reg);
  const bool decrement=ext==0x36||ext==0x37,increment=ext==0x34||ext==0x35;
  if(decrement&&base_reg)base=uint16_t(base-1);
  const uint32_t address=uint32_t(base)*16;
  const bool access=!load||(integer_memory?it!=0:ft!=0);
  // Validate every selected lane before stores or VI pre-decrements commit.
  if(access)for(unsigned n=0;n<4;n++)if(mask&(8u>>n))validate_vu0_word(address+n*4);
  if(!access){ /* Constant destination suppresses reads, address update still applies. */ }
  else if(integer_memory){
   if(load){uint32_t value=vi(it);for(unsigned n=0;n<4;n++)if(mask&(8u>>n))value=vu0_read_word(address+n*4)&0xffff;put_vi(it,value);}
   else{const uint32_t value=vi(it);for(unsigned n=0;n<4;n++)if(mask&(8u>>n))vu0_write_word(address+n*4,value);}
  }else if(load){
   auto result=vf(ft);for(unsigned n=0;n<4;n++)if(mask&(8u>>n))lane(result,n,vu0_read_word(address+n*4));
   if(ft)vu0_vectors[ft]=result;
  }else{
   const auto source=vf(fs);for(unsigned n=0;n<4;n++)if(mask&(8u>>n))vu0_write_word(address+n*4,lane(source,n));
  }
  if(decrement)put_vi(base_reg,base);
  if(increment)put_vi(base_reg,uint16_t(base+1));
 }
 cop2_macros++;cop2_last_macro=instruction;return true;
}
}
