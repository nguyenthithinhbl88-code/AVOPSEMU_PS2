#include "ps2_ee.hpp"
#include <stdexcept>
#include <sstream>
#include <array>
namespace ps2 {
bool Ee::ipu_read(uint32_t a,unsigned n,uint64_t& v)const{
 if((n!=4&&n!=8)||(a&(n-1)))return false;
 switch(a){
 case 0x10002000:v=0;break; // no VDEC/FDEC result or running command in this subset
 case 0x10002004:if(n!=4)return false;v=0;break;
 case 0x10002010:if(n!=4)return false;v=ipu.control|(ipu.fifo_qwords&15u);break; // IFC = qwords in input FIFO (PS2Tek/PCSX2)
 case 0x10002020:if(n!=4)return false;v=ipu.bp;break;
 case 0x10002030:v=0;break; // reset TOP, no bitstream input/decoding implemented
 case 0x10002034:if(n!=4)return false;v=0;break;
 default:return false;
 }
 ipu.reads++;return true;
}
// Bitstream byte `index` of the input FIFO: qwords in queue order, bytes in memory (little-endian) order; bit 7 of a byte is the first bit.
static uint8_t ipu_stream_byte(const std::array<Register,Ee::Ipu::fifo_depth>& f,unsigned index){
 const Register& q=f[index/16];const unsigned i=index%16;
 return uint8_t((i<8?q.low>>(i*8):q.high>>((i-8)*8))&0xff);
}
// Reads `bytes` bytes starting `skip_bits` after BP (commands SETIQ/SETVQ). All-or-nothing: if the FIFO does not hold BP+skip+8*bytes bits nothing changes.
bool Ee::ipu_fifo_fetch(unsigned skip_bits,uint8_t* out,unsigned bytes){
 const uint64_t start=uint64_t(ipu.bp)+skip_bits,end=start+uint64_t(bytes)*8;
 if(end>uint64_t(ipu.fifo_qwords)*128)return false;
 for(unsigned i=0;i<bytes;i++){
  const uint64_t bit=start+uint64_t(i)*8;const unsigned b=unsigned(bit>>3),sh=unsigned(bit&7);
  const unsigned hi=ipu_stream_byte(ipu.fifo,b),lo=sh?ipu_stream_byte(ipu.fifo,b+1):0u; // sh>0 implies byte b+1 is inside `end`
  out[i]=uint8_t(((hi<<8|lo)>>(8-sh))&0xff);
 }
 const unsigned drop=unsigned(end/128);
 for(unsigned i=0;i+drop<ipu.fifo_qwords;i++)ipu.fifo[i]=ipu.fifo[i+drop];
 for(unsigned i=ipu.fifo_qwords-drop;i<ipu.fifo_qwords;i++)ipu.fifo[i]=Register{};
 ipu.fifo_qwords-=drop;ipu.bp=uint32_t(end%128);ipu.fifo_bits_consumed+=uint64_t(bytes)*8+skip_bits;
 return true;
}
bool Ee::ipu_write(uint32_t a,unsigned n,uint64_t value){
 if((n!=4&&n!=8)||(a&(n-1)))return false;
 const uint32_t v=uint32_t(value);
 if(a==0x10002000){
  const unsigned cmd=v>>28;
  if(cmd!=0&&cmd!=5&&cmd!=6&&cmd!=9)throw std::runtime_error("IPU MPEG/bitstream command unsupported; only BCLR/SETIQ/SETVQ/SETTH bootstrap commands implemented");
  if(cmd==0){ipu.bp=v&127;if(ipu.fifo_qwords)ipu.fifo_clears++;ipu.fifo_qwords=0;ipu.fifo={};} // BCLR clears the input FIFO (PCSX2 ipuBCLR)
  else if(cmd==9){ipu.threshold0=uint16_t(v&511);ipu.threshold1=uint16_t((v>>16)&511);}
  else{
   // SETIQ (5): bits 0-5 FB = bitstream bits to skip, bit 27 IQM = 0 intra / 1 non-intra, then 64 bytes of matrix. SETVQ (6): no options, 32 bytes = 16 RGB16 CLUT entries.
   // The consumer is synchronous: if the FIFO is short the command stops explicitly instead of going BUSY, because no IPU_TO DMA exists to refill it.
   const unsigned skip=cmd==5?(v&63u):0u,bytes=cmd==5?64u:32u;
   uint8_t data[64]={};
   if(!ipu_fifo_fetch(skip,data,bytes)){
    std::ostringstream o;o<<(cmd==5?"IPU SETIQ":"IPU SETVQ")<<" input FIFO starved: needs "<<(uint64_t(ipu.bp)+skip+uint64_t(bytes)*8)<<" bits (BP="<<ipu.bp<<", FB="<<skip<<") but holds "<<unsigned(ipu.fifo_qwords)*128u<<"; IPU_TO DMA refill/BUSY timing not implemented";
    throw std::runtime_error(o.str());
   }
   if(cmd==5){const bool non_intra=(v>>27)&1u;auto& m=non_intra?ipu.niq:ipu.iq;for(unsigned i=0;i<64;i++)m[i]=data[i];if(non_intra)ipu.setiq_nonintra++;else ipu.setiq_intra++;}
   else{for(unsigned i=0;i<16;i++)ipu.vqclut[i]=uint16_t(data[2*i]|(data[2*i+1]<<8));ipu.setvq++;}
  }
  ipu.commands++;ipu.writes++;intc_stat|=1u<<8;return true;
 }
 if(a==0x10002010&&n==4){
  if(v&0x40000000){ipu.control=0;ipu.bp=0;ipu.resets++;if(ipu.fifo_qwords)ipu.fifo_clears++;ipu.fifo_qwords=0;ipu.fifo={};} // RST also empties the FIFO (PCSX2 ipuSoftReset)
  else {ipu.control=v&0x07f30000;if((ipu.control&0x30000)==0x30000)ipu.control=(ipu.control&~0x30000u)|0x10000;}
  ipu.writes++;return true;
 }
 // BP and TOP are produced by the IPU; software cannot write their state.
 if((a==0x10002020&&n==4)||a==0x10002030||(a==0x10002034&&n==4)){ipu.writes++;return true;}
 return false;
}
std::string Ee::ipu_diagnostic()const{
 std::ostringstream o;o<<"IPU bootstrap only: CTRL="<<std::hex<<ipu.control<<" BP="<<ipu.bp<<" TH0="<<ipu.threshold0<<" TH1="<<ipu.threshold1<<std::dec<<" commands="<<ipu.commands<<" resets="<<ipu.resets<<" reads="<<ipu.reads<<" writes="<<ipu.writes<<"\r\n";
 o<<"IPU input FIFO: qwords="<<std::dec<<ipu.fifo_qwords<<"/"<<Ipu::fifo_depth<<" pushes="<<ipu.fifo_pushes<<" clears="<<ipu.fifo_clears<<" (CPU 128-bit writes to 10007010 queue data; assumed 8-qword depth; only SETIQ/SETVQ consume it)\r\n";
 o<<"IPU SETIQ intra="<<ipu.setiq_intra<<" non-intra="<<ipu.setiq_nonintra<<" SETVQ="<<ipu.setvq<<" FIFO bits consumed="<<ipu.fifo_bits_consumed<<"\r\n";
 o<<"IPU IQ[0..15]=";for(unsigned i=0;i<16;i++)o<<(i?",":"")<<std::hex<<unsigned(ipu.iq[i]);o<<" NIQ[0..15]=";for(unsigned i=0;i<16;i++)o<<(i?",":"")<<std::hex<<unsigned(ipu.niq[i]);
 o<<" VQCLUT[0..3]=";for(unsigned i=0;i<4;i++)o<<(i?",":"")<<std::hex<<unsigned(ipu.vqclut[i]);o<<std::dec<<"\r\n";
 o<<"BCLR/SETTH/SETIQ/SETVQ complete synchronously with INTC IRQ8. No IPU_TO/IPU_FROM DMA, IDEC/BDEC/VDEC/FDEC/CSC/PACK, image output, BUSY or starvation timing. CMD/TOP remain reset-zero in this subset.\r\n";return o.str();
}
}
