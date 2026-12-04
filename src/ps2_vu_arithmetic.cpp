#include "ps2_ee.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
namespace ps2 {
namespace {
static_assert(sizeof(float)==4&&std::numeric_limits<float>::is_iec559,"VU functional arithmetic requires IEEE binary32 host floats");
uint32_t bits(float v){uint32_t r;std::memcpy(&r,&v,4);return r;}
float raw(uint32_t v){float r;std::memcpy(&r,&v,4);return r;}
float input(uint32_t v){
 const unsigned exp=(v>>23)&255;
 if(!exp)v&=0x80000000u;
 else if(exp==255)v=(v&0x80000000u)|0x7f7fffffu;
 return raw(v);
}
uint32_t get(Register v,unsigned c){return uint32_t((c<2?v.low:v.high)>>((c&1)*32));}
void set(Register& v,unsigned c,uint32_t word){auto& half=c<2?v.low:v.high;const auto s=(c&1)*32;half=(half&~(uint64_t(0xffffffff)<<s))|(uint64_t(word)<<s);}
uint32_t ordered(uint32_t v){return (v&0x80000000u)?~v:v^0x80000000u;}
enum class Op {Add,Sub,Mul,Madd,Msub,Max,Min,Cross};
}
bool Ee::cop2_arithmetic(uint32_t ins){
 if(!(ins&(1u<<25)))return false;
 const unsigned fn=ins&63,ext=(ins&3)|((ins>>4)&0x7c);
 const bool special=fn>=0x3c;
 if(special?(ext>0x2e||ext==0x2b):fn>0x2f)return false;
 require_cop2_idle();
 const unsigned fs=(ins>>11)&31,ft=(ins>>16)&31,fd=(ins>>6)&31,mask=(ins>>21)&15;
 const Register zero{0,0x3f80000000000000ull};
 const auto source=fs?vu0_vectors[fs]:zero,other=ft?vu0_vectors[ft]:zero,acc=vu0_acc;
 if(special&&((ext>=0x10&&ext<=0x17)||ext==0x1d)){
  auto result=ft?vu0_vectors[ft]:zero;const unsigned shifts[]={0,4,12,15};
  for(unsigned c=0;c<4;c++)if(mask&(8u>>c)){
   const uint32_t value=get(source,c);uint32_t converted;
   if(ext==0x1d)converted=value&0x7fffffffu;
   else if(ext<0x14)converted=bits(std::ldexp(float(int32_t(value)),-int(shifts[ext&3])));
   else{
    const double scaled=std::ldexp(double(input(value)),int(shifts[ext&3]));
    converted=scaled>=2147483648.0?0x7fffffffu:scaled<=-2147483648.0?0x80000000u:uint32_t(int32_t(scaled));
   }
   set(result,c,converted);
  }
  if(ft)vu0_vectors[ft]=result;
 }else if(special&&ext==0x1f){
  const uint32_t w=get(other,3);const int32_t boundary=int32_t((w&0x7f800000u)?w&0x7fffffffu:0x007fffffu);
  uint32_t flags=0;
  for(unsigned c=0;c<3;c++){
   const uint32_t v=get(source,c);
   if(int32_t(v)>boundary)flags|=1u<<(c*2);
   if(int32_t(v^0x80000000u)>boundary)flags|=2u<<(c*2);
  }
  vu0_control[18]=((vu0_control[18]<<6)|flags)&0xffffff;
 }else{
  Op operation=Op::Add;int broadcast=-1;bool to_acc=special;
  if(!special){
   if(fn<0x1c){
    const Op table[]={Op::Add,Op::Sub,Op::Madd,Op::Msub,Op::Max,Op::Min,Op::Mul};
    operation=table[fn>>2];broadcast=int(fn&3);
   }else if(fn<0x28){
    const Op table[]={Op::Mul,Op::Max,Op::Mul,Op::Min,Op::Add,Op::Madd,Op::Add,Op::Madd,Op::Sub,Op::Msub,Op::Sub,Op::Msub};
    operation=table[fn-0x1c];broadcast=(fn==0x1d||fn==0x1e||fn==0x1f||fn==0x22||fn==0x23||fn==0x26||fn==0x27)?4:5;
   }else{
    const Op table[]={Op::Add,Op::Madd,Op::Mul,Op::Max,Op::Sub,Op::Msub,Op::Cross,Op::Min};operation=table[fn-0x28];
   }
  }else{
   if(ext<0x10){const Op table[]={Op::Add,Op::Sub,Op::Madd,Op::Msub};operation=table[ext>>2];broadcast=int(ext&3);}
   else if(ext<=0x1e){operation=Op::Mul;broadcast=ext<0x1c?int(ext&3):ext==0x1c?5:4;}
   else if(ext<0x28){const Op table[]={Op::Add,Op::Madd,Op::Add,Op::Madd,Op::Sub,Op::Msub,Op::Sub,Op::Msub};operation=table[ext-0x20];broadcast=(ext&2)?4:5;}
   else{const Op table[]={Op::Add,Op::Madd,Op::Mul,Op::Add,Op::Sub,Op::Msub,Op::Cross};operation=table[ext-0x28];}
  }
  auto result=to_acc?acc:(fd?vu0_vectors[fd]:zero);
  uint32_t mac=vu0_control[17];
  // OPMULA/OPMSUB always operate on xyz; all other operations use DEST.
  const unsigned destinations=operation==Op::Cross?14:mask;
  for(unsigned c=0;c<4;c++)if(destinations&(8u>>c)){
   unsigned left=c,right=c;
   if(operation==Op::Cross){left=(c+1)%3;right=(c+2)%3;}
   const uint32_t left_bits=get(source,left);
   const uint32_t right_bits=broadcast>=0?(broadcast<4?get(other,unsigned(broadcast)):vu0_control[broadcast==4?21:22]):get(other,right);
   if(operation==Op::Max||operation==Op::Min){
    const bool choose_left=operation==Op::Max?ordered(left_bits)>=ordered(right_bits):ordered(left_bits)<=ordered(right_bits);
    set(result,c,choose_left?left_bits:right_bits);continue;
   }
   const float a=input(left_bits),b=input(right_bits);float value;
   if(operation==Op::Add)value=a+b;
   else if(operation==Op::Sub)value=a-b;
   else if(operation==Op::Mul||(operation==Op::Cross&&to_acc))value=a*b;
   else{volatile float product=a*b;value=operation==Op::Madd?input(get(acc,c))+product:input(get(acc,c))-product;}
   uint32_t word=bits(value);const unsigned shift=3-c,exp=(word>>23)&255;
   uint32_t f=(word&0x80000000u)?0x10:0;
   if(!(word&0x7fffffffu))f|=1;
   else if(!exp){f|=0x101;word&=0x80000000u;}
   else if(exp==255){f|=0x1000;word=(word&0x80000000u)|0x7f7fffffu;}
   mac=(mac&~(0x1111u<<shift))|(f<<shift);set(result,c,word);
  }
  if(to_acc)vu0_acc=result;else if(fd)vu0_vectors[fd]=result;
  if(operation!=Op::Max&&operation!=Op::Min){
   vu0_control[17]=mac;
   const uint32_t current=(mac&15?1u:0)|(mac&0xf0?2u:0)|(mac&0xf00?4u:0)|(mac&0xf000?8u:0);
   vu0_control[16]=(vu0_control[16]&0xff0u)|current|(current<<6);
  }
 }
 vu0_arithmetic++;cop2_last_macro=ins;return true;
}
}
