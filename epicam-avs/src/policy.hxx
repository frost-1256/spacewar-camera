// SPDX-License-Identifier: MIT
#pragma once
struct Location { uint32_t Revision, Dimensions, Panel, Rotation, Order; };
constexpr Location Placement(unsigned camera) { return {2,0,camera ? 0x2Cu : 0x24u,0,0xFFFFFFFF}; }
static_assert(sizeof(Location)==20);
constexpr bool PhotoScope(unsigned pin) { return pin==2 || pin==0xFFFFFFFFu; }
constexpr bool CanArm(unsigned state, unsigned long long now, unsigned long long armed)
{
    return !state || (state==2 && now-armed>=2000000);
}
constexpr bool ValidTrigger(unsigned flags) { return !flags || (flags&8)!=0; }
// Everything that any pin can deliver. The order inside of a pin is the one here.
struct Format { int W,H; unsigned Interval; };              // Interval: 100 ns per frame
constexpr unsigned k30=333333, k60=166667, k120=83333;
constexpr Format formats[]={
    {1920,1080,k30},{1920,1080,k60},{1280,720,k30},{1280,720,k60},{1280,720,k120},{3840,2160,k30},
    {4608,3456,k30},{4096,3072,k30},{4080,3072,k30},{2304,1728,k30},{2032,1536,k30},
    {1920,1080,k120},{8192,6144,k30},{8160,6144,k30}};
constexpr unsigned kFormats=sizeof formats/sizeof formats[0];
constexpr unsigned Bytes(const Format& f) { return static_cast<unsigned>(f.W)*static_cast<unsigned>(f.H)*3/2; }
constexpr unsigned kMinBytes=Bytes(formats[2]), kMaxBytes=Bytes(formats[12]);
// Bit = index in formats
constexpr unsigned Offer(unsigned camera,unsigned pin)
{
    const unsigned video[]={0x005,0x83F,0x02F}, photo[]={0x245,0x10A5,0x2525};
    return camera>2 || pin>2 ? 0 : pin==2 ? photo[camera] : video[camera];
}
constexpr bool Near(long long interval,unsigned want) { return interval>=want-100ll && interval<=want+100ll; }
constexpr unsigned FindFormat(unsigned camera,unsigned pin,int w,int h,long long interval)
{
    for (unsigned i=0;i<kFormats;++i)
        if ((Offer(camera,pin)>>i&1) && formats[i].W==w && formats[i].H==h && Near(interval,formats[i].Interval)) return i;
    return kFormats;
}
// Formats that only differ in their rate share one picture.
constexpr unsigned Picture(unsigned format)
{
    unsigned i=0;
    while (formats[i].W!=formats[format].W || formats[i].H!=formats[format].H) ++i;
    return i;
}
// What the connected pins of one camera ask for together
struct Needs {
    int W,H;
    unsigned Interval;                                      // the shortest, 0: no pin
    constexpr void Add(const Format& f)
    {
        if (f.W>=8000) return; // single shot only
        if (f.W>W) W=f.W;
        if (f.H>H) H=f.H;
        if (!Interval || f.Interval<Interval) Interval=f.Interval;
    }
};
// The smallest live-proven mode of the sensor. The rate goes before the size: no mode has both 60 frames and 12.5 megapixels,
// a photo beside such a video is scaled up.
constexpr unsigned Select(unsigned camera,const Needs& n)
{
    unsigned stock=0;
    if (camera==EPC_FRONT) stock=n.W>2304 || n.H>1728 ? 0 : n.W>1920 || n.H>1080 ? 1 : 2;
    else if (camera==EPC_WIDE) stock=n.Interval && n.Interval<=k120 ? 6 : n.Interval && n.Interval<=k60 ? 4 : n.W>2048 || n.H>1152 ? (n.H>2160 ? 1 : 5) : 3;
    else stock=n.Interval && n.Interval<=k60 ? 3 : n.W>2032 || n.H>1536 ? (n.H>2296 ? 1 : 2) : 4;
    return stock;
}
// May a running mode stay although another one would do?
inline bool Covers(unsigned profile,const Needs& n)
{
    const auto& f=epc_format_table[profile];
    return static_cast<int>(f.Width)>=n.W && static_cast<int>(f.Height)>=n.H && epc_mode_table[profile].FrameUs*10u<=n.Interval+n.Interval/50;
}
// Every how manieth frame of the sensor a pin gets
constexpr unsigned Every(unsigned interval,unsigned frameUs) { const unsigned n=(interval/10+frameUs/2)/frameUs; return n ? n : 1; }
constexpr bool Due(unsigned seq,unsigned last,unsigned every) { return seq-last>=every; }
// Lines of 2^exponent seconds
inline unsigned LinesOf(unsigned profile,int exponent)
{
    const auto& m=epc_mode_table[profile];
    const unsigned lines=static_cast<unsigned>(static_cast<unsigned long long>(m.FrameLength)*1000000/m.FrameUs>>-exponent);
    return lines ? lines : 1;
}
// Bands of whole pairs of rows. There are more of them than threads, so that fast cores take more than slow ones.
constexpr unsigned kThreads=8, kBands=16;
constexpr unsigned BandStart(unsigned h,unsigned band) { return h*band/kBands & ~1u; }
// The memory of a stopped engine may only be used again if nothing can write there any more.
constexpr bool Unsafe(bool quiet,bool stuck,unsigned unwind) { return !quiet || stuck || unwind; }
constexpr unsigned kRevivals=3;                 // without help from a client
enum class Match { Bad, Query, Short, Ok };
constexpr Match CheckVideo(const Format& want,int w,int h,unsigned compression,unsigned bits,unsigned planes,unsigned image,
                           long long interval,unsigned size,unsigned required)
{
    if (w!=want.W || h!=want.H || compression!=0x3231564E ||
        bits!=12 || planes!=1 || image!=Bytes(want) || !Near(interval,want.Interval)) return Match::Bad;
    return !size ? Match::Query : size<required ? Match::Short : Match::Ok;
}
struct Owner {
    unsigned Sensor, Mask;
    bool Claim(unsigned camera,unsigned pin) {
        if (pin>=3 || camera>=3 || (Mask && camera!=Sensor) || (Mask&(1u<<pin))) return false;
        Sensor=camera;
        Mask|=1u<<pin;
        return true;
    }
    bool Drop(unsigned pin) { Mask &= ~(1u<<pin); return !Mask; }
};
constexpr unsigned Photo=0,Torch=8,Flash=9,Focus=13,FocusState=20;
constexpr bool ValidMode(unsigned sensor,unsigned id,unsigned long long flags,bool set)
{
    if (id==Photo) return !flags;
    if (!sensor) return false;
    switch (id) {
    case Torch: return flags<=1;
    case Flash: return flags<=1 || flags==4;
    case Focus: return flags==1 || flags==2 || flags==4 || flags==256;
    case FocusState: return !set;
    default: return false;
    }
}
template<class F> auto Illuminate(F send,unsigned id,unsigned mode,unsigned mean)
{
    EPIFLASH_TORCH t{150};
    EPIFLASH_FLASH f{300,150};
    if (id==Torch && mode) return send(IOCTL_EPIFLASH_TORCH,&t,sizeof t);
    if (id==Flash && (mode==1 || (mode==4 && mean<75))) return send(IOCTL_EPIFLASH_FLASH,&f,sizeof f);
    return send(IOCTL_EPIFLASH_OFF,nullptr,0);
}

inline unsigned StillLines(unsigned from,unsigned to,unsigned lines)
{
    const auto& a=epc_mode_table[from];
    const auto& b=epc_mode_table[to];
    const auto us=(static_cast<unsigned long long>(lines)*a.FrameUs+a.FrameLength/2)/a.FrameLength;
    const auto n=(us*b.FrameLength+b.FrameUs/2)/b.FrameUs;
    const unsigned limit=epc_format_table[to].ExposureMax;
    return n>limit ? limit : n ? static_cast<unsigned>(n) : 1;
}
inline bool GoodStill(const epc_receiver_report& r)
{
    return r.Quiet && r.Halted && r.FrameValid && r.FramesDone==2 && !r.Result.Status &&
           !r.Teardown.Status && !r.Frame.HeadBad && !r.Frame.TailBad &&
           !r.GateAfter.Bank.Gfsr && !(r.GateAfter.Bank.Fsr&EPC_CB_FAULTS);
}
