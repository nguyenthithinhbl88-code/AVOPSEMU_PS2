#include "ps2_ee.hpp"
#include <sstream>
#include <iomanip>
#include <stdexcept>
namespace ps2 {
namespace {
uint32_t* dma_register(Ee::Dma& d,unsigned offset,unsigned channel){
 switch(offset){case 0:return &d.chcr;case 0x10:return &d.madr;case 0x20:return &d.qwc;case 0x30:return &d.tadr;case 0x40:if(channel<3)return &d.asr0;break;case 0x50:if(channel<3)return &d.asr1;break;case 0x80:if(channel<3||channel>=8)return &d.sadr;break;}return nullptr;
}
int bootstrap_slot(unsigned channel,unsigned offset){
 if(channel>=3&&offset==0x40)return 0;
 if(channel>=3&&offset==0x50)return 1;
 if(channel>=3&&channel<=7&&offset==0x80)return 2;
 return -1;
}
std::runtime_error unsupported(const char* name,uint32_t a){std::ostringstream o;o<<name<<" @ 0x"<<std::hex<<a;return std::runtime_error(o.str());}
}
void Ee::reset_hardware(){dma_bootstrap_slots={};dma_bootstrap_writes=0;sif0_waits=0;smflg_polls=smflg_idle_reads=0;smflg_last=0;gs_write_history={};gs_write_count=0;timers={};dma={};dmac={};sif={};intc_stat=intc_mask=gif_ctrl=gif_mode=0;dma_enable=0x1201;bus_phase=video_dot=video_line=0;video_frames=hardware_ticks=dma_quadwords=interrupts=dma_tags=0;hblank=vblank=previous_gs_irq=false;}
bool Ee::mmio_read(uint32_t a,uint32_t& v)const{
 if(vif_read(a,v))return true;
 if(a>=0x10000000&&a<0x10002000){unsigned n=(a-0x10000000)/0x800,off=(a-0x10000000)%0x800;if(n<4){const auto& t=timers[n];switch(off){case 0:v=t.count;return true;case 0x10:v=t.mode;return true;case 0x20:v=t.compare;return true;case 0x30:if(n<2){v=t.hold;return true;}break;}}return false;}
 for(unsigned n=0;n<dma.size();n++)if(a>=dma_bases[n]&&a<dma_bases[n]+0x100){auto copy=dma[n];if(auto reg=dma_register(copy,a-dma_bases[n],n)){v=*reg;return true;}const auto slot=bootstrap_slot(n,a-dma_bases[n]);if(slot>=0){v=dma_bootstrap_slots[n][unsigned(slot)];return true;}return false;}
 if(a>=0x1000e000&&a<=0x1000e060&&!(a&15)){v=dmac[(a-0x1000e000)/16];return true;}
 switch(a){
 case 0x1000f000:v=intc_stat;return true;case 0x1000f010:v=intc_mask;return true;
 case 0x1000f520:v=dma_enable;return true;case 0x1000f590:v=dma_enable;return true;
 case 0x1000f200:v=sif[0];return true;case 0x1000f210:v=sif[1];return true;case 0x1000f220:v=sif[2];return true;case 0x1000f230:v=sif[3];smflg_polls++;if(smflg_idle_reads&&v!=smflg_last)smflg_idle_reads=0;smflg_last=v;if(++smflg_idle_reads>=smflg_idle_limit){std::ostringstream o;o<<"EE is stuck polling SIF SMFLG=0x"<<std::hex<<v<<" ("<<std::dec<<smflg_idle_reads<<" unchanged reads): waiting for an IOP-side flag (SIFINIT 0x10000 / CMDINIT 0x20000 / BOOTEND 0x40000) but the IOP/SIF is not emulated @ 0x1000f230";throw std::runtime_error(o.str());}return true;case 0x1000f240:v=sif[4]|0xf0000102;return true;case 0x1000f260:v=sif[5];return true;
 case 0x10003000:v=gif_ctrl;return true;case 0x10003010:v=gif_mode;return true;
 case 0x10003020:v=(gif_mode&5)|(gif_ctrl&8)|((dma[2].chcr&0x100)?0xe00:0);return true;
 case 0x10003040:v=uint32_t(gs.gif_tag_low);return true;case 0x10003050:v=uint32_t(gs.gif_tag_low>>32);return true;case 0x10003060:v=uint32_t(gs.gif_tag_high);return true;case 0x10003070:v=uint32_t(gs.gif_tag_high>>32);return true;
 case 0x10003080:{unsigned nr=gs.gif_format>=2?1:gs.gif_nreg;v=nr?((gs.gif_remaining+nr-1)/nr)&0x7fff:0;if(gs.gif_remaining&&nr)v|=((gs.gif_cursor%nr+1)&15)<<16;return true;}
 case 0x10003090:{unsigned nr=gs.gif_format>=2?1:gs.gif_nreg;v=nr?((gs.gif_remaining+nr-1)/nr)&0x7fff:0;return true;}case 0x100030a0:v=uint32_t(gs.gif_tag_low);return true;
 default:return false;
 }
}
bool Ee::mmio_write(uint32_t a,uint32_t v){
 if(vif_write(a,v))return true;
 if(a>=0x10000000&&a<0x10002000){unsigned n=(a-0x10000000)/0x800,off=(a-0x10000000)%0x800;if(n<4){auto& t=timers[n];switch(off){case 0:t.count=uint16_t(v);t.divider=0;return true;case 0x10:t.mode=uint16_t((t.mode&0xc00&~v)|(v&0x3ff));t.divider=0;return true;case 0x20:t.compare=uint16_t(v);return true;case 0x30:if(n<2){t.hold=uint16_t(v);return true;}break;}}return false;}
 for(unsigned n=0;n<dma.size();n++)if(a>=dma_bases[n]&&a<dma_bases[n]+0x100){
  auto& d=dma[n];unsigned off=a-dma_bases[n];auto reg=dma_register(d,off,n);if(!reg){
   const auto slot=bootstrap_slot(n,off);if(slot<0)return false;
   if(d.chcr&0x100)throw unsupported("DMA bootstrap slot write while running unsupported",a);
   // The firmware clears common bank layouts even on channels without these registers.
   // Retain a bounded 32-bit reference-style backing slot; never start a transfer.
   dma_bootstrap_slots[n][unsigned(slot)]=v;dma_bootstrap_writes++;return true;
  }
  if(off==0&&(v&0x100)&&n==5){
   // SIF0 (IOP->EE). ps2tek (SIF/DMA): a SIF0 transfer started while its FIFO is empty simply keeps running until the
   // IOP fills the FIFO. The IOP is not emulated, so arm the channel (STR stays set) and never fabricate data or completion.
   if(dmac[0]&0x3fe)throw unsupported("DMAC cycle stealing/MFIFO/stall control not implemented",0x1000e000);
   if((d.chcr&0x100)&&v!=d.chcr)throw unsupported("Changing active SIF0 DMA control unsupported",a);
   if(!(d.chcr&0x100))sif0_waits++;
   d.chcr=v;return true;
  }
  if(off==0&&(v&0x100)){
   if(n>2||(n<2&&(v&12))||(n==2&&(v&12)>4))throw unsupported("Only normal VIF0/VIF1 and normal/source-chain GIF DMA implemented",a);
   if(n==1&&!(v&1))throw unsupported("Reverse VIF1 DMA readback unsupported",a);
   if((v&12)==4&&((v&0x40)||((v>>4)&3)==3))throw unsupported("GIF chain TTE/invalid ASP unsupported",a);
   if((d.chcr&0x100)&&v!=d.chcr)throw unsupported("Changing active DMA control unsupported",a);
   if(dmac[0]&0x3fe)throw unsupported("DMAC cycle stealing/MFIFO/stall control not implemented",0x1000e000);
  }
  if(off!=0&&(d.chcr&0x100))throw unsupported("DMA address/count write while running unsupported",a);
  if(off==0x10||off==0x30||off==0x40||off==0x50)v&=0xfffffff0;
  if(off==0x20)v&=0xffff;
  if(off==0x80)v&=0x3ff0;
  if(off==0&&!(d.chcr&0x100)&&(v&0x100)){
   const unsigned id=(v>>28)&7;
   d.chain_end=(v&12)==4&&d.qwc&&(id==0||id==7||((v&0x80)&&(v&0x80000000u)));
   d.follow_madr=(v&12)==4&&d.qwc&&id==1;
  }
  *reg=v;return true;
 }
 if(a>=0x1000e000&&a<=0x1000e060&&!(a&15)){unsigned i=(a-0x1000e000)/16;if(i==1){dmac[1]&=~(v&0xe3ff);dmac[1]^=v&0x63ff0000;}else dmac[i]=v;return true;}
 switch(a){
 case 0x1000f000:intc_stat&=~(v&0x7fff);return true;case 0x1000f010:intc_mask^=v&0x7fff;return true;
 case 0x1000f520:return true; // Read-only status alias.
 case 0x1000f590:dma_enable=v;return true;
 case 0x1000f200:smflg_idle_reads=0;sif[0]=v;return true;case 0x1000f210:return true; // SMCOM is owned by IOP.
 case 0x1000f220:smflg_idle_reads=0;sif[2]|=v;return true;case 0x1000f230:smflg_idle_reads=0;sif[3]&=~v;return true;
 case 0x1000f240:smflg_idle_reads=0;sif[4]=(sif[4]&~0x100u)|(v&0x100);return true;case 0x1000f260:smflg_idle_reads=0;sif[5]=v;return true;
 case 0x10003000:
  if(v&1){gs.gif_remaining=gs.gif_cursor=0;gs.gif_tag_low=gs.gif_tag_high=0;gs.gif_faulted=false;gs.gif_format=gs.gif_nreg=0;}
  gif_ctrl=v&8;return true;
 case 0x10003010:gif_mode=v&5;return true;
 case 0x10003020:case 0x10003040:case 0x10003050:case 0x10003060:case 0x10003070:case 0x10003080:case 0x10003090:case 0x100030a0:return true; // Read-only diagnostics.
 default:return false;
 }
}
void Ee::update_interrupts(){
 bool line=gs.irq();if(line&&!previous_gs_irq)intc_stat|=1;previous_gs_irq=line;
 cop0[13]=(cop0[13]&~0xc00u)|((intc_stat&intc_mask)?0x400u:0)|(((dmac[1]&(dmac[1]>>16)&0x63ff)||(dmac[1]&0x8000))?0x800u:0);
}
bool Ee::take_interrupt(){
 if((cop0[12]&0x10007)!=0x10001||!(cop0[12]&cop0[13]&0x8c00))return false;
 cop0[14]=delay?pc-4:pc;cop0[13]=(cop0[13]&~0x8000007cu)|(delay?0x80000000u:0);cop0[12]|=2;
 pc=(cop0[12]&(1u<<22))?0xbfc00400:0x80000200;next=pc+4;delay=false;interrupts++;return true;
}
void Ee::hardware_tick(){
 if(random_reloaded)random_reloaded=false;else cop0[1]=(cop0[1]<=cop0[6]||cop0[1]>47)?47:cop0[1]-1;
 hardware_ticks++;if(cop0[9]==cop0[11])cop0[13]|=0x8000;
 if(++bus_phase<2){update_interrupts();return;}bus_phase=0;
 bool old_h=hblank,old_v=vblank;const bool pal=((gs.regs[1]>>13)&3)==3;
 unsigned line_clocks=pal?9436:9370,lines=pal?312:262,active_lines=pal?286:240;
 if(++video_dot>=line_clocks){video_dot=0;if(++video_line>=lines){video_line=0;video_frames++;gs.regs[15]^=0x2000;}}
 hblank=video_dot>=line_clocks*4/5;vblank=video_line>=active_lines;
 bool rise_h=!old_h&&hblank;
 if(rise_h)gs.event(4);
 if(!old_v&&vblank){intc_stat|=4;gs.event(8);}if(old_v&&!vblank)intc_stat|=8;
 for(unsigned i=0;i<4;i++){
  auto& t=timers[i];if(!(t.mode&0x80))continue;
  const bool gate=(t.mode&8)?vblank:hblank,old_gate=(t.mode&8)?old_v:old_h;
  // Functional gate approximation: blank timing is deliberately approximate.
  if((t.mode&4)&&!((t.mode&3)==3&&!(t.mode&8))){unsigned gm=(t.mode>>4)&3;if(gm==0&&gate)continue;if((gm==1&&!old_gate&&gate)||(gm==2&&old_gate&&!gate)||(gm==3&&old_gate!=gate)){t.count=0;t.divider=0;}}
  unsigned clock=t.mode&3;if(clock==3){if(!rise_h)continue;}else{unsigned div=clock==0?1:clock==1?16:256;if(++t.divider<div)continue;t.divider=0;}
  uint16_t previous=t.count;t.count++;
  if(t.count==t.compare){if((t.mode&0x100)&&!(t.mode&0x400)){t.mode|=0x400;intc_stat|=1u<<(9+i);}if(t.mode&0x40)t.count=0;}
  if(previous==0xffff&&(t.mode&0x200)&&!(t.mode&0x800)){t.mode|=0x800;intc_stat|=1u<<(9+i);}
 }
 for(unsigned channel=0;channel<3;channel++){
  auto& d=dma[channel];
  if(!(d.chcr&0x100)||!(dmac[0]&1)||(dma_enable&0x10000))continue;
  if(channel==2&&((gif_ctrl&8)||(gif_mode&1)))continue;
  if(channel<2&&(vif[channel].regs[0]&(0x3f00u|0x800000u)))continue;
  if(dmac[0]&0x3fe)throw unsupported("Active DMA uses unsupported D_CTRL mode",0x1000e000);
  if((dmac[2]&0x80000000u)&&!(dmac[2]&(1u<<(16+channel))))continue;
  if(channel==2)gif_dma_tick();else vif_dma_tick(channel);
 }

 update_interrupts();
}
std::string Ee::hardware_diagnostic()const{
 std::ostringstream o;o<<"EE hardware: approximate 1 instruction/EE tick, 2 EE ticks/bus tick; video/gates not cycle accurate.\r\n";
 o<<"INTC_STAT="<<std::hex<<intc_stat<<" MASK="<<intc_mask<<" D_ENABLE="<<dma_enable<<" interrupt entries="<<std::dec<<interrupts<<"\r\n";
 o<<"Bus model video="<<video_line<<":"<<video_dot<<" frames="<<video_frames<<" DMA tags="<<dma_tags<<" DMA QW="<<dma_quadwords<<"\r\n";
 for(unsigned i=0;i<4;i++)o<<"T"<<i<<" COUNT="<<std::hex<<timers[i].count<<" MODE="<<timers[i].mode<<" COMP="<<timers[i].compare<<" HOLD="<<timers[i].hold<<"\r\n";
 for(unsigned i=0;i<dmac.size();i++)o<<"DMAC global["<<i<<"]="<<std::hex<<dmac[i]<<"\r\n";
 for(unsigned i=0;i<dma.size();i++)o<<"DMA"<<std::dec<<i<<" CHCR="<<std::hex<<dma[i].chcr<<" MADR="<<dma[i].madr<<" QWC="<<dma[i].qwc<<" TADR="<<dma[i].tadr<<" ASR="<<dma[i].asr0<<":"<<dma[i].asr1<<" SADR="<<dma[i].sadr<<"\r\n";
 o<<"SIF0 DMA armed waiting for IOP FIFO data (IOP not emulated, no data fabricated): starts="<<std::dec<<sif0_waits<<" running="<<((dma[5].chcr&0x100)?1:0)<<"\r\n";
 o<<"DMA unused bootstrap slots: writes="<<std::dec<<dma_bootstrap_writes<<" (compatibility storage, not functional ASR/SADR on these channels)\r\n";
 for(unsigned n=0;n<dma.size();n++)for(unsigned off:{0x40u,0x50u,0x80u}){const auto slot=bootstrap_slot(n,off);if(slot>=0)o<<"DMA_BOOT["<<std::hex<<(dma_bases[n]+off)<<"]="<<dma_bootstrap_slots[n][unsigned(slot)]<<"\r\n";}
 o<<"SIF SMFLG polls: total="<<std::dec<<smflg_polls<<" consecutive unchanged="<<smflg_idle_reads<<" (limit "<<smflg_idle_limit<<")\r\n";
 o<<"SIF (IOP not running; no fabricated reply): ";for(auto value:sif)o<<std::hex<<value<<" ";o<<"\r\nGIF CTRL="<<gif_ctrl<<" MODE="<<gif_mode<<"\r\n";return o.str();
}
void Ee::dma_demo(){
 gpu_demo(); // Reuse authored packet data, but send it via DMA instead of CPU SQ.
 const uint32_t code[]={0x08040000,0};for(unsigned i=0;i<2;i++)write(0x100000+i*4,code[i],4);
 write(0x1000a010,0x100,4);write(0x1000a020,1+(read(0x100,8)&0x7fff),4);write(0x1000e000,1,4);write(0x1000a000,0x101,4);
}
}
