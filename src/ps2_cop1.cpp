#include "ps2_ee.hpp"
#include <cmath>
#include <cstring>
#include <sstream>
#include <stdexcept>
namespace ps2 {
void Ee::require_cop1()const{
 if(!(cop0[12]&0x20000000))throw std::runtime_error("EE COP1 unusable (Status.CU1=0); coprocessor exception entry unimplemented");
}
bool Ee::cop1_transfer(uint32_t ins){
 require_cop1();
 const unsigned format=(ins>>21)&31,rt=(ins>>16)&31,fs=(ins>>11)&31,fd=(ins>>6)&31;
 auto put=[&](uint32_t v){if(rt)r[rt].low=uint64_t(int64_t(int32_t(v)));};
 if(format==16){
  if((ins&63)!=6||rt)return false; // MOV.S has ft=0 and copies raw bits, including non-IEEE patterns.
  fpr[fd]=fpr[fs];return true;
 }
 if(ins&0x7ff)return false;
 switch(format){
 case 0:put(fpr[fs]);return true; // MFC1: sign extend into GPR low 64, preserve upper 64.
 case 4:fpr[fs]=uint32_t(r[rt].low);return true;
 case 2:if(fs!=0&&fs!=31)return false;put(fs==0?fcr0:fcr31);return true;
 case 6:
  if(fs==0)return true; // FCR0 is read-only.
  if(fs!=31)return false;
  // EE control bits: C=23, cause=14..17, sticky=3..6; fixed bits 24 and 0 are one.
  fcr31=(uint32_t(r[rt].low)&0x0083c078u)|0x01000001u;return true;
 default:return false;
 }
}
namespace {
// EE FPU numeric model (EE Core User's Manual; PCSX2 FPU.cpp behaviour): single precision only, no NaN/Inf/denormal operands.
// Operands with exponent 0 read as signed zero, exponent 255 reads as +/-Fmax. Results that overflow become +/-Fmax, denormal results become signed zero.
// Host round-to-nearest is used; the real FPU truncates toward zero (documented deviation, only visible in the last mantissa bit).
constexpr uint32_t kC=0x00800000,kI=0x00020000,kD=0x00010000,kO=0x00008000,kU=0x00004000,kSI=0x40,kSD=0x20,kSO=0x10,kSU=0x08,kFmax=0x7f7fffff;
float as_f(uint32_t v){float f;std::memcpy(&f,&v,4);return f;}
uint32_t as_u(float f){uint32_t v;std::memcpy(&v,&f,4);return v;}
float clean(uint32_t v){const uint32_t e=v&0x7f800000u;if(e==0)return as_f(v&0x80000000u);if(e==0x7f800000u)return as_f((v&0x80000000u)|kFmax);return as_f(v);}
// Each arithmetic step is forced through a volatile float so the host cannot fuse a multiply-add or keep extended precision.
float mul(float a,float b){volatile float r=a*b;return r;}
float add(float a,float b){volatile float r=a+b;return r;}
float sub(float a,float b){volatile float r=a-b;return r;}
float div(float a,float b){volatile float r=a/b;return r;}
// Returns true when overflow ended the operation (underflow is not examined then).
bool overflow(uint32_t& x,uint32_t& fcr,uint32_t flags){
 if((x&0x7fffffffu)==0x7f800000u){x=(x&0x80000000u)|kFmax;fcr|=flags;return true;}
 if(flags&kO)fcr&=~kO;
 return false;
}
void underflow(uint32_t& x,uint32_t& fcr,uint32_t flags){
 if((x&0x7f800000u)==0&&(x&0x007fffffu)!=0){x&=0x80000000u;fcr|=flags;}
 else if(flags&kU)fcr&=~kU;
}
uint32_t fp_max(uint32_t a,uint32_t b){const int32_t x=int32_t(a),y=int32_t(b);return uint32_t((x<0&&y<0)?(x<y?x:y):(x>y?x:y));}
uint32_t fp_min(uint32_t a,uint32_t b){const int32_t x=int32_t(a),y=int32_t(b);return uint32_t((x<0&&y<0)?(x>y?x:y):(x<y?x:y));}
}
bool Ee::cop1_arith(uint32_t ins){
 require_cop1();
 const unsigned format=(ins>>21)&31,ft=(ins>>16)&31,fs=(ins>>11)&31,fd=(ins>>6)&31,funct=ins&63;
 uint32_t& c=fcr31;
 if(format==20){ // CVT.S.W: fd = (float)(int32)fs, ft must be zero
  if(funct!=0x20||ft)return false;
  fpr[fd]=as_u(float(int32_t(fpr[fs])));fpu_arith_ops++;return true;
 }
 if(format!=16)return false;
 const uint32_t S=fpr[fs],T=fpr[ft];
 // Result writers: dest 0 = fd, 1 = accumulator.
 auto finish=[&](float v,bool to_acc)->void{uint32_t x=as_u(v);if(!overflow(x,c,kO|kSO))underflow(x,c,kU|kSU);(to_acc?fpu_acc:fpr[fd])=x;};
 switch(funct){
 case 0x00:finish(add(clean(S),clean(T)),false);break;                  // ADD.S
 case 0x01:finish(sub(clean(S),clean(T)),false);break;                  // SUB.S
 case 0x02:finish(mul(clean(S),clean(T)),false);break;                  // MUL.S
 case 0x03:{                                                            // DIV.S
  if((T&0x7f800000u)==0){c|=((S&0x7f800000u)==0)?(kI|kSI):(kD|kSD);fpr[fd]=((S^T)&0x80000000u)|kFmax;break;}
  uint32_t x=as_u(div(clean(S),clean(T)));if(!overflow(x,c,0))underflow(x,c,0);fpr[fd]=x;break;}
 case 0x04:{                                                            // SQRT.S fd,ft (fs must be zero)
  if(fs)return false;
  c&=~(kI|kD);
  if((T&0x7f800000u)==0)fpr[fd]=T&0x80000000u;
  else if(T&0x80000000u){c|=kI|kSI;fpr[fd]=as_u(std::sqrt(std::fabs(clean(T))));}
  else fpr[fd]=as_u(std::sqrt(clean(T)));
  break;}
 case 0x05:if(ft)return false;fpr[fd]=S&0x7fffffffu;c&=~(kO|kU);break;  // ABS.S
 case 0x07:if(ft)return false;fpr[fd]=S^0x80000000u;c&=~(kO|kU);break;  // NEG.S
 case 0x16:{                                                            // RSQRT.S fd,fs,ft
  c&=~(kD|kI);
  if((T&0x7f800000u)==0){c|=kD|kSD;fpr[fd]=(T&0x80000000u)|kFmax;break;}
  float q;
  if(T&0x80000000u){c|=kI|kSI;q=div(clean(S),std::sqrt(std::fabs(clean(T))));}
  else q=div(clean(S),std::sqrt(clean(T)));
  uint32_t x=as_u(q);if(!overflow(x,c,0))underflow(x,c,0);fpr[fd]=x;break;}
 case 0x18:if(fd)return false;finish(add(clean(S),clean(T)),true);break; // ADDA.S
 case 0x19:if(fd)return false;finish(sub(clean(S),clean(T)),true);break; // SUBA.S
 case 0x1a:if(fd)return false;finish(mul(clean(S),clean(T)),true);break; // MULA.S
 case 0x1c:finish(add(clean(fpu_acc),clean(as_u(mul(clean(S),clean(T))))),false);break; // MADD.S: fd = ACC + fs*ft
 case 0x1d:finish(sub(clean(fpu_acc),clean(as_u(mul(clean(S),clean(T))))),false);break; // MSUB.S: fd = ACC - fs*ft
 case 0x1e:if(fd)return false;finish(add(clean(fpu_acc),mul(clean(S),clean(T))),true);break; // MADDA.S: ACC += fs*ft
 case 0x1f:if(fd)return false;finish(sub(clean(fpu_acc),mul(clean(S),clean(T))),true);break; // MSUBA.S: ACC -= fs*ft
 case 0x24:{                                                            // CVT.W.S: truncate toward zero, saturate out of range
  if(ft)return false;
  if((S&0x7f800000u)<=0x4e800000u)fpr[fd]=uint32_t(int32_t(as_f(S)));
  else fpr[fd]=(S&0x80000000u)?0x80000000u:0x7fffffffu;
  break;}
 case 0x28:fpr[fd]=fp_max(S,T);c&=~(kO|kU);break;                       // MAX.S
 case 0x29:fpr[fd]=fp_min(S,T);c&=~(kO|kU);break;                       // MIN.S
 case 0x30:case 0x32:case 0x34:case 0x36:{                              // C.F / C.EQ / C.LT / C.LE (fd must be zero)
  if(fd)return false;
  bool r=false;const float a=clean(S),b=clean(T);
  if(funct==0x32)r=a==b;else if(funct==0x34)r=a<b;else if(funct==0x36)r=a<=b;
  c=r?(c|kC):(c&~kC);break;}
 default:return false;
 }
 fpu_arith_ops++;return true;
}
std::string Ee::cop1_diagnostic()const{
 std::ostringstream o;o<<"COP1 register/memory moves + EE single-precision arithmetic (ADD/SUB/MUL/DIV/SQRT/RSQRT/ABS/NEG/MAX/MIN, ACC forms, CVT.W.S/CVT.S.W, C.F/EQ/LT/LE); host round-to-nearest, no FPU exceptions.\r\n";
 o<<"FPU arithmetic ops="<<std::dec<<fpu_arith_ops<<" ACC="<<std::hex<<fpu_acc<<"\r\n";
 o<<"FCR0="<<std::hex<<fcr0<<" FCR31="<<fcr31<<" CU1="<<bool(cop0[12]&0x20000000)<<"\r\n";
 for(unsigned i=0;i<32;i++)o<<"f"<<std::dec<<i<<"="<<std::hex<<fpr[i]<<"\r\n";
 return o.str();
}
}
