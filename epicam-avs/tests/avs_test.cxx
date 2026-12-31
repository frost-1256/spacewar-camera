// SPDX-License-Identifier: MIT
#include "../../epicam/tests/soc_io.hxx"
#include "../../epicam/tests/isp_reference.hxx"
#include <chrono>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>
#include <string>
#include <fstream>
#include <cstdlib>
using ULONG=unsigned long;
using UCHAR=unsigned char;
#define METHOD_BUFFERED 0
#define FILE_WRITE_ACCESS 2u
#define CTL_CODE(t,f,m,a) (((t)<<16)|((a)<<14)|((f)<<2)|(m))
#include "../../src/epiflash_ioctl.h"
#include "../src/policy.hxx"

// The lists and the choice of the sensor mode as they were ordered, written down once more
struct Row { unsigned Camera; int W,H; unsigned Fps,Pins; };            // Pins: 3 preview and capture, 4 photo, 7 all
static const Row kRows[]={
    {0,1920,1080,30,7},{0,1280,720,30,7},{0,4608,3456,30,4},{0,2304,1728,30,4},
    {1,1920,1080,120,3},{1,8192,6144,30,4},{2,8160,6144,30,4},
    {1,3840,2160,30,7},{1,1920,1080,60,3},{1,1920,1080,30,7},{1,1280,720,120,3},{1,1280,720,60,3},{1,1280,720,30,7},{1,4096,3072,30,4},
    {2,3840,2160,30,7},{2,1920,1080,60,3},{2,1920,1080,30,7},{2,1280,720,60,3},{2,1280,720,30,7},{2,4080,3072,30,4},{2,2032,1536,30,4}};
static long long IntervalOf(unsigned fps) { return fps==30 ? 333333 : fps==60 ? 166667 : 83333; }
static void Formats()
{
    unsigned offered=0;
    for (unsigned s=0;s<3;++s) for (unsigned pin=0;pin<3;++pin) for (unsigned mask=Offer(s,pin);mask;mask&=mask-1) ++offered;
    for (const Row& r : kRows) for (unsigned pin=0;pin<3;++pin) {
        const unsigned i=FindFormat(r.Camera,pin,r.W,r.H,IntervalOf(r.Fps));
        const bool has=(r.Pins>>pin&1)!=0;
        CHECK((i<kFormats)==has);
        if (!has) continue;
        --offered;
        CHECK(formats[i].W==r.W && formats[i].H==r.H && formats[Picture(i)].W==r.W && Picture(i)<=i);
        CHECK(FindFormat(r.Camera,pin,r.H,r.W,IntervalOf(r.Fps))==kFormats && FindFormat(r.Camera,pin,r.W,r.H,IntervalOf(r.Fps)+500)==kFormats && FindFormat(3,pin,r.W,r.H,IntervalOf(r.Fps))==kFormats);
    }
    CHECK(!offered && Picture(1)==0 && Picture(3)==2 && Picture(4)==2);
    // video, photo (0: not connected) -> stock mode
    struct Case { unsigned Camera; int W,H; unsigned Fps; int PhotoW,PhotoH; unsigned Mode; };
    const Case cases[]={
        {0,1920,1080,30,0,0,2},{0,1280,720,30,1920,1080,2},{0,1920,1080,30,2304,1728,1},{0,1920,1080,30,4608,3456,0},{0,0,0,0,4608,3456,0},
        {1,1920,1080,30,0,0,3},{1,1280,720,30,1280,720,3},{1,3840,2160,30,0,0,5},{1,1920,1080,30,3840,2160,5},{1,1920,1080,30,4096,3072,1},{1,3840,2160,30,4096,3072,1},
        {1,1920,1080,120,0,0,6},{1,1920,1080,30,8192,6144,3},{2,1280,720,30,8160,6144,4},
        {1,1920,1080,60,0,0,4},{1,1280,720,60,4096,3072,4},{1,1280,720,120,0,0,6},{1,1280,720,120,3840,2160,6},
        {2,1920,1080,30,0,0,4},{2,1920,1080,30,2032,1536,4},{2,3840,2160,30,0,0,2},{2,1280,720,30,4080,3072,1},{2,1920,1080,60,0,0,3},{2,1280,720,60,4080,3072,3}};
    for (const Case& c : cases) {
        Needs n{};
        if (c.W) n.Add({c.W,c.H,static_cast<unsigned>(IntervalOf(c.Fps))});
        if (c.PhotoW) n.Add({c.PhotoW,c.PhotoH,k30});
        const unsigned p=epc_profile_of(c.Camera,Select(c.Camera,n)+1);
        CHECK(p<EPC_PROFILE_COUNT && epc_mode_table[p].Stock==c.Mode);
        // Only a photo larger than a fast mode is not covered.
        const bool scaled=c.Fps>30 && c.PhotoW && (static_cast<int>(epc_format_table[p].Width)<c.PhotoW || static_cast<int>(epc_format_table[p].Height)<c.PhotoH);
        CHECK(Covers(p,n)==!scaled);
        epc_layout ring;
        epc_layout_of(p,1,&ring);
        CHECK(ring.Size<=EPC_POOL_LIMIT && ring.Room>=epc_raw_pitch(p)*epc_format_table[p].Height);
        for (int e=-14;e<=-5;++e) {                         // the same time in each mode
            const double seconds=static_cast<double>(LinesOf(p,e))*epc_mode_table[p].FrameUs/1e6/epc_mode_table[p].FrameLength;
            const double line=epc_mode_table[p].FrameUs/1e6/epc_mode_table[p].FrameLength;
            CHECK(seconds<=std::pow(2.0,e)+line && seconds>=std::pow(2.0,e)-line);
        }
    }
    Needs fast{}, large{};
    fast.Add({1280,720,k60});
    large.Add({3840,2160,k30});
    CHECK(!Covers(1,fast) && !Covers(1,large) && Covers(5,large) && Covers(6,large) && Covers(7,fast) && Covers(8,fast) && !Covers(8,large));
    // Slower pins: every frame, every second, every fourth, also if some were skipped
    CHECK(Every(k30,33311)==1 && Every(k30,16611)==2 && Every(k60,16611)==1 && Every(k60,16664)==1 && Every(k30,8333)==4 && Every(k60,8333)==2 && Every(k120,8333)==1);
    for (unsigned every : {1u,2u,4u}) for (unsigned start : {0u,0xFFFFFFF0u}) {
        unsigned last=start, given=0, first=0;
        for (unsigned seq=1;seq<=400;++seq) if (Due(seq,last,every)) { if (given) CHECK(seq-last==every); else first=seq; last=seq; ++given; }
        CHECK(first<=every && given==(400-first)/every+1);
    }
}
static void Policy()
{
    Formats();
    Owner owner{};
    for (unsigned s=0;s<3;++s) {
        auto loc=Placement(s);
        uint32_t expected[]={2,0,s?44u:36u,0,0xFFFFFFFF};
        CHECK(!memcmp(&loc,expected,20));
        CHECK(CheckVideo({1280,720,k30},720,1280,0x3231564E,12,1,1382400,333333,152,152)==Match::Bad);
        CHECK(ValidTrigger(0) && ValidTrigger(8) && ValidTrigger(12) && !ValidTrigger(4));
        CHECK(CanArm(0,0,0) && !CanArm(1,3000000,0) && !CanArm(2,2000000,1) && CanArm(2,2000001,1));
        CHECK(PhotoScope(2) && PhotoScope(0xffffffff) && !PhotoScope(1));
        CHECK(epc_gain_code(s,8192)==(s==0?960u:s==1?15872u:1024u));
        for (unsigned i=0;i<3;++i) {
            CHECK(owner.Claim(s,i));
            CHECK(!owner.Claim(s,i) && !owner.Claim((s+1)%3,(i+1)%3));
        }
        CHECK(!owner.Drop(1) && !owner.Drop(0) && owner.Drop(2));
        for (const Format& z : formats) {
            const unsigned bytes=z.W*z.H*3/2;
            CHECK(Bytes(z)==bytes && bytes>=kMinBytes && bytes<=kMaxBytes && z.W%4==0 && z.H%4==0);
            auto test=[=](unsigned size,int w,int h,unsigned image,long long interval) { return CheckVideo(z,w,h,0x3231564E,12,1,image,interval,size,152); };
            const long long at=z.Interval;
            CHECK(test(0,z.W,z.H,bytes,at)==Match::Query && test(151,z.W,z.H,bytes,at)==Match::Short && test(152,z.W,z.H,bytes,at)==Match::Ok && test(152,z.W,z.H,bytes,at-1)==Match::Ok);
            CHECK(test(152,z.H,z.W,bytes,at)==Match::Bad && test(152,z.W,z.H,bytes-1,at)==Match::Bad && test(152,z.W+2,z.H,bytes,at)==Match::Bad && test(152,z.W,z.H,bytes,at*2)==Match::Bad);
            CHECK(CheckVideo(z,z.W,z.H,0x32595559,12,1,bytes,at,152,152)==Match::Bad);
            CHECK(BandStart(z.H,0)==0 && BandStart(z.H,kBands)==static_cast<unsigned>(z.H));
            for (unsigned b=0;b<kBands;++b) CHECK(BandStart(z.H,b)%2==0 && BandStart(z.H,b)<BandStart(z.H,b+1) && BandStart(z.H+6,b)%2==0);
        }
        for (unsigned bits=0;bits<8;++bits) CHECK(Unsafe((bits&1)!=0,(bits&2)!=0,bits&4)==(bits!=1));   // quiet, not stuck, unmapped: open again
        CHECK(ValidMode(s,Photo,0,true) && !ValidMode(s,Photo,1,true));
        for (unsigned m : {1u,2u,4u,256u}) CHECK(ValidMode(s,Focus,m,true)==(s!=0));
        CHECK(ValidMode(s,FocusState,0,false)==(s!=0) && !ValidMode(s,FocusState,0,true));
        CHECK(ValidMode(s,Torch,1,true)==(s!=0) && !ValidMode(s,Torch,2,true));
        CHECK(ValidMode(s,Flash,4,true)==(s!=0) && !ValidMode(s,Flash,2,true));
        CHECK(epc_gain_code(s,256)==epc_format_table[s].GainMin && epc_gain_code(s,4096)==(s==1 ? 15360u : epc_format_table[s].GainMax));
        CHECK(epc_gain_code(s,512)==(s==2 ? 64u : s==1 ? 8192u : 512u));
    }
    auto send=[](unsigned code,void* input,unsigned size) {
        if (code==IOCTL_EPIFLASH_TORCH) CHECK(size==4 && static_cast<ULONG*>(input)[0]==150);
        if (code==IOCTL_EPIFLASH_FLASH) {
            auto& v=*static_cast<EPIFLASH_FLASH*>(input);
            CHECK(size==8 && v.CurrentMa==300 && v.DurationMs==150);
        }
        if (code==IOCTL_EPIFLASH_OFF) CHECK(!input && !size);
        return code;
    };
    CHECK(Illuminate(send,Torch,1,0)==IOCTL_EPIFLASH_TORCH);
    CHECK(Illuminate(send,Torch,0,0)==IOCTL_EPIFLASH_OFF);
    CHECK(Illuminate(send,Flash,1,150)==IOCTL_EPIFLASH_FLASH);
    CHECK(Illuminate(send,Flash,4,140)==IOCTL_EPIFLASH_OFF);
    CHECK(Illuminate(send,Flash,4,50)==IOCTL_EPIFLASH_FLASH);
    epc_search a{};
    epc_controls c{0,0,0,EPC_CONTINUOUS};
    for (int i=0;i<90 && !a.Settled;++i) {
        const int d=int(a.Position)-640;
        epc_search_step(&a,&c,1000000-d*d);
    }
    CHECK(a.Settled && a.Position==642);
    for (int i=0;i<7;++i) epc_search_step(&a,&c,100);
    CHECK(!a.Settled);
    c.FocusMode=EPC_LOCK; ++c.Serial;
    const auto pos=a.Position;
    for (int i=0;i<15;++i) epc_search_step(&a,&c,0);
    CHECK(a.Position==pos && a.Settled);
}
static void Run(unsigned sensor,unsigned fault)
{
    Soc soc;
    soc.Phone();
    soc.Stride=sensor==2 ? 2544 : 0;
    soc.Camera=static_cast<int>(sensor);
    soc.Ring=soc.VotesAllowed=soc.Ife0Allowed=soc.MmuClksAllowed=soc.DmaTranslated=true;
    AllowReceiver(soc,true);
    soc.MapBank(true);
    const Before before(soc);
    auto io=IoOf(soc);
    io.Write=[](void* arg,uint32_t a,uint32_t v) {
        auto& s=*static_cast<Soc*>(arg);
        s.Write32(a,v);
        if ((a==EPC_MMU_CLK_HF0 || a==EPC_MMU_CLK_HF1 || a==EPC_MMU_CLK_TCU) && (v&1))
            s.MmuClkAt[a&4095]=s.Now+1750;
    };
    std::vector<uint8_t> dma(EPC_RING_SIZE);
    epc_dma d{soc.DmaHost=dma.data(),soc.DmaPhysical=0x100000,1,soc.DmaSize=EPC_RING_SIZE,
        [](void* arg,uint32_t slot) { auto& s=*static_cast<Soc*>(arg); CHECK(s.Latched!=0x120000+slot*0x520000); }};
    epc_live live{};
    epc_core core{};
    auto report=std::make_unique<epc_receiver_report>();
    auto scratch=std::make_unique<epc_smmu>();
    epc_controls ctrl{200,512,5000,EPC_MANUAL,500,1};
    CHECK(epc_stream_start(&live,&core,&io,sensor,&d,scratch.get(),report.get())==EPC_OK);
    CHECK(live.GainQ8==512 && live.Isp.Lines==(sensor==0?0x6ECu:sensor==1?0x820u:0xCF3u));
    CHECK((soc.Sensor[0x202]*256+soc.Sensor[0x203])==live.Isp.Lines);
    CHECK((soc.Sensor[0x204]*256+soc.Sensor[0x205])==epc_gain_code(sensor,512));
    CHECK(!soc.Written && soc.Sensor[0x104]==0);
    auto start=soc.SensorWrites.size();
    if (fault==2) soc.NackWriteAt=static_cast<unsigned>(start+2);
    if (fault==2) CHECK(!report->Af.Parked);
    bool nack=false;
    uint64_t prev=0;
    for (unsigned n=0;n<1500 && live.Retired<12;++n) {
        soc.Advance(1000);
        const auto old=live.Retired;
        const int status=epc_stream_step(&live,&ctrl);
        if (fault==2 && status==EPC_CCI_NACK) { nack=true; break; }
        if (status) printf("s %u fault %u status %d n %u addr %x val %x count %u\n",sensor,fault,status,n,core.Failure.Address,core.Failure.Value,live.Retired);
        CHECK(status==EPC_OK);
        if (old!=live.Retired) {
            CHECK(live.Latest==old%4 && prev<live.Timestamp);
            prev=live.Timestamp;
            if (live.Retired==11) live.Held=live.Latest;
            if (live.Retired==5) {
                CHECK(live.Isp.Lines==200 && live.Isp.Gain==(sensor==2?64u:sensor==1?8192u:512u));
                CHECK(live.Isp.Red>4096 && live.Isp.Blue>4096);
                if (sensor) CHECK(live.Search.Settled);
                ctrl.Lines=ctrl.GainQ8=ctrl.Kelvin=0;
            }
        }
    }
    CHECK(soc.SensorWrites[start].Address==0x104 && soc.SensorWrites[start].Value==1);
    CHECK(soc.SensorWrites[start+1].Address==0x202 && soc.SensorWrites[start+1].Bytes==(sensor==2?2u:1u));
    CHECK(soc.Sensor[0x104]==0);
    CHECK(nack==(fault==2));
    if (!fault) {
        // Keep C in the ISP while A latches. The next requeue must skip C.
        CHECK(live.Held==2);
        while (live.Retired<13) {
            soc.Advance(1000);
            CHECK(epc_stream_step(&live,&ctrl)==EPC_OK);
        }
        CHECK(soc.Pending==0x120000+3*0x520000);
        live.Held=4;
    }
    if (fault!=2) CHECK(live.Retired>=12 && (live.Isp.Lines!=200 || live.Isp.Gain!=(sensor==2?64u:sensor==1?8192u:512u)));
    if (fault==1) {
        soc.CancelAt=1;
        CHECK(epc_stream_step(&live,&ctrl)==EPC_CANCELLED);
    }
    epc_stream_stop(&live);
    CHECK(report->Quiet && !report->Teardown.Status && !soc.DmaPossible());
    CHECK(sensor ? report->Af.Parked && report->Af.CurrentDac==report->Af.Infinity : soc.Lens.empty());
    before.CheckRestored(soc);
}
// The exposure loop against a sensor that shows a write only some frames later. Everything that reaches the registers counts.
struct Scene {
    unsigned Sensor, Delay;
    epc_live Live{};
    epc_controls Auto{};
    std::vector<uint64_t> Shown;                            // exposure of the frames to come
    unsigned Writes=0, Frame=0, LastWrite=0, Reversals=0;
    int Direction=0;
    double Light=1;
    Scene(unsigned sensor,unsigned delay,unsigned lines,unsigned gain):Sensor(sensor),Delay(delay)
    {
        Live.Isp.Lines=lines;
        Live.GainQ8=gain;
        Live.Isp.Gain=epc_gain_code(sensor,gain);
        Shown.assign(delay,Product());
    }
    // What the sensor really does with the codes
    uint64_t Product() const
    {
        const uint64_t code=Live.Isp.Gain;
        const uint64_t q=Sensor==2 ? code*8 : Sensor==1 ? 256ull*16384/(16384-code) : 256ull*1024/(1024-code);
        return Live.Isp.Lines*q;
    }
    unsigned Y() const { return static_cast<unsigned>(std::min(959.0,Light*static_cast<double>(Shown.front()))); }
    unsigned Step()
    {
        const unsigned y=Y();
        const uint64_t old=Product();
        const int write=epc_live_ae(Sensor,y,&Auto,&Live);
        const uint64_t now=Product();
        CHECK(write || now==old);
        if (write) {
            CHECK(!Writes || Frame-LastWrite>=3);           // never before the last one shows
            const int direction=now>old ? 1 : -1;
            if (Direction && direction!=Direction) ++Reversals;
            Direction=direction;
            ++Writes;
            LastWrite=Frame;
        }
        Shown.push_back(now);
        Shown.erase(Shown.begin());
        ++Frame;
        return y;
    }
    // Frames until the picture has reached its final brightness. On the way it only moves in one direction.
    unsigned Settle(const char* what,int direction)
    {
        const unsigned from=Frame, writes=Writes;
        Reversals=0;
        Direction=0;
        unsigned last=Y(), settled=0;
        for (unsigned i=0;i<90;++i) {
            const unsigned y=Step();
            CHECK(direction>0 ? y>=last : direction<0 ? y<=last : y==last);
            if (y!=last) settled=Frame-from;
            last=y;
        }
        CHECK(!Reversals && Frame-LastWrite>40);            // and then not one more write
        CHECK(settled<=3*(Writes-writes)+Delay-2);
        printf("AE sensor %u delay %u %-28s %2u frames, %2u writes, Y %u\n",Sensor,Delay,what,settled,Writes-writes,last);
        return settled;
    }
};
static void Exposure()
{
    for (unsigned s=0;s<3;++s) for (unsigned delay : {2u,3u}) {
        const unsigned start[]={0x06EC,0x0820,0x0F00}, longest=epc_format_table[s].ExposureMax;
        const auto inside=[](const Scene& x) { return x.Y()>=192 && x.Y()<=260; };
        const auto lit=[](Scene& x,double y) { x.Light=y/static_cast<double>(x.Shown.front()); };
        Scene steady(s,delay,start[s],512);
        lit(steady,225);
        CHECK(steady.Settle("steady",0)==0 && steady.Writes==0);
        // Noise inside of the comfort zone never writes
        for (int i=0;i<400;++i) { lit(steady,193+(i*37)%67); steady.Step(); }
        CHECK(steady.Writes==0);
        for (double factor : {0.6,1.6}) {
            Scene x(s,delay,longest/3,256);
            lit(x,225*factor);
            CHECK(x.Settle(factor<1 ? "light x 0.6" : "light x 1.6",factor<1 ? 1 : -1)<=12 && inside(x));
        }
        // Ten times: at 1.65 (or 0.65) per write and three frames for each, twelve frames are not enough.
        Scene dark(s,delay,longest/2,256);
        lit(dark,225);
        dark.Light/=10;
        CHECK(dark.Settle("light x 0.1",1)<=22+delay && inside(dark) && dark.Writes<=8);
        Scene bright(s,delay,longest/2,256);
        lit(bright,225);
        bright.Light*=10;
        CHECK(bright.Settle("light x 10",-1)<=22+delay && inside(bright) && bright.Writes<=8);
        // The start of the stream in both
        Scene open(s,delay,start[s],512);
        lit(open,40);
        CHECK(open.Settle("start, Y 40",1)<=19+delay && inside(open));
        Scene sun(s,delay,start[s],512);
        lit(sun,3000);
        CHECK(sun.Settle("start, clipped",-1)<=28+delay && inside(sun));
        // At the limits: it stays there without another write
        Scene night(s,delay,start[s],512);
        lit(night,1);
        (void)night.Settle("night",1);
        CHECK(night.Live.Isp.Lines==longest && night.Live.GainQ8==EPC_LIVE_GAIN_MAX(s) && night.Y()<192);
        // Time first and gain last, and back in the other order
        Scene order(s,delay,longest/2,256);
        order.Light=1e-9;
        while (order.Live.Isp.Lines<longest) { CHECK(order.Live.GainQ8<=258); order.Step(); }
        order.Light=1;
        while (order.Live.GainQ8>258) { CHECK(order.Live.Isp.Lines+1>=longest); order.Step(); }
        order.Step();
        // Every step stays within the limits of one write
        for (unsigned y : {0u,1u,3u,50u,191u,261u,400u,959u}) {
            Scene one(s,delay,longest/2,300);
            const double before=static_cast<double>(one.Live.Isp.Lines)*one.Live.GainQ8;
            CHECK(epc_live_ae(s,y,&one.Auto,&one.Live)==1 && one.Live.AeWait==2);
            const double ratio=static_cast<double>(one.Live.Isp.Lines)*one.Live.GainQ8/before;
            CHECK(ratio>0.64 && ratio<1.66 && (ratio>1)==(y<225));
            const auto kept=one.Live.Isp;
            for (int i=0;i<2;++i) CHECK(epc_live_ae(s,959-y,&one.Auto,&one.Live)==0 && one.Live.Isp.Lines==kept.Lines && one.Live.Isp.Gain==kept.Gain);
        }
        // Manual values: at once, and no second write
        Scene manual(s,delay,longest/2,300);
        manual.Auto.Lines=100;
        manual.Auto.GainQ8=512;
        CHECK(epc_live_ae(s,30,&manual.Auto,&manual.Live)==1 && manual.Live.Isp.Lines==100 && manual.Live.GainQ8==512);
        for (int i=0;i<20;++i) CHECK(epc_live_ae(s,30,&manual.Auto,&manual.Live)==0);
    }
    // White balance: not while the exposure moves, not from black or clipped frames, and still in a still scene
    epc_live w{};
    w.Isp={0,0,4096,4096,4096};
    for (epc_meter m : {epc_meter{100,200,100,15},epc_meter{100,200,100,851},epc_meter{0,0,0,200}}) { epc_live_awb(&m,&w); CHECK(w.Isp.Red==4096 && w.Isp.Blue==4096); }
    const epc_meter warm={200,300,150,240};
    w.AeWait=1;
    epc_live_awb(&warm,&w);
    CHECK(w.Isp.Red==4096);
    w.AeWait=0;
    unsigned last=4096;
    for (int i=0;i<60;++i) { epc_live_awb(&warm,&w); CHECK(w.Isp.Red>=last && w.Isp.Red-last<=256); last=w.Isp.Red; }
    CHECK(last>6144-48 && last<=6144 && w.Isp.Blue>8192-48 && w.Isp.Blue<=8192);
    const auto noise=[&](int i) { const epc_meter m={199u+i%3,300,150,240}; epc_live_awb(&m,&w); };
    for (int i=0;i<60;++i) noise(i);                        // drifts to where the noise does not reach the threshold
    const auto still=w.Isp;
    for (int i=0;i<300;++i) { noise(i); CHECK(w.Isp.Red==still.Red && w.Isp.Blue==still.Blue); }
    for (uint32_t r : {200u}) { const epc_meter m={r,300,150,240}; epc_live_awb(&m,&w); CHECK(w.Isp.Red==still.Red && w.Isp.Blue==still.Blue); }
}
// Lines in one or both directions, blurred by the distance of the lens from the focus, at some brightness
static void Sharpness()
{
    // The score itself: the same for the same picture at another exposure, and for lines in both directions
    for (unsigned s=1;s<3;++s) {
        const auto& f=epc_format_table[s];
        const uint32_t pitch=epc_raw_pitch(s);
        std::vector<uint8_t> raw(pitch*f.Height);
        const auto paint=[&](int kind,double light,double contrast) {
            for (uint32_t y=0;y<f.Height;++y) for (uint32_t x=0;x<f.Width;++x) {
                const bool dark=kind==0 ? x/10%2 : kind==1 ? y/10%2 : (x/10+y/10)%2;
                const auto v=static_cast<uint32_t>(64+light*(dark ? 1-contrast : 1+contrast)+0.5);
                auto* p=&raw[y*pitch+x/4*5];
                p[x%4]=static_cast<uint8_t>(v>>2);
                p[4]=static_cast<uint8_t>((p[4]&~(3u<<x%4*2))|(v&3)<<x%4*2);
            }
            return epc_focus_score(s,raw.data());
        };
        const auto across=paint(0,240,0.5), down=paint(1,240,0.5), both=paint(2,240,0.5);
        CHECK(across>10000 && down>across*8/10 && down<across*12/10 && both>across*3/2);
        for (double light : {80.0,120.0,480.0}) { const auto other=paint(2,light,0.5); CHECK(other>both*98ull/100 && other<both*102ull/100); }
        CHECK(paint(2,240,0.25)<both*26ull/100 && paint(2,240,0.25)>both*24ull/100 && paint(2,240,0)==0 && paint(2,0,0)==0);
    }
    // The search: shallow depth of field, a lens that moves within two frames, light that drifts, noise
    unsigned longest=0, seed=5;
    int worst=0;
    for (int peak=0;peak<=1000;peak+=13) for (double drift : {-0.15,0.0,0.15}) for (double width : {30.0,80.0}) for (bool fade : {false,true}) {
        epc_search a{};
        const epc_controls c{0,0,0,EPC_CONTINUOUS,0,1,0};
        std::vector<unsigned> lens(3,a.Position);
        unsigned n=0;
        for (;n<200 && !a.Settled;++n) {
            const double d=(static_cast<double>(lens.front())-peak)/width, light=1+drift*n/80;
            seed=seed*1664525+1013904223;
            const double noise=1+((seed>>24)/255.0-0.5)*0.004;
            // As epc_focus_score has it: energy and squared brightness both follow the light
            // The scene may lose contrast before the last pass, which then has to do without the best score of the others.
            const double energy=(20000/(1+d*d)+500)*light*light*noise*(fade && a.Phase==3 ? 0.6 : 1);
            epc_search_step(&a,&c,static_cast<uint32_t>(energy/(light*light)));
            lens.push_back(a.Position);
            lens.erase(lens.begin());
        }
        const int off=std::abs(static_cast<int>(a.Position)-peak);
        CHECK(a.Settled && a.Phase==EPC_SEARCH_DONE && off<=8);
        worst=std::max(worst,off);
        longest=std::max(longest,n);
        const auto rest=a.Position;
        for (int i=0;i<100;++i) epc_search_step(&a,&c,a.Score*9/10);
        CHECK(a.Position==rest && a.Settled);
    }
    printf("AF: at most %d units beside the focus, %u frames\n",worst,longest);
}
// The exposure stands still during a sweep, but not if there is nothing to see.
static void Sweep()
{
    for (int dark=0;dark<2;++dark) {
        Soc soc;
        soc.Phone();
        soc.Camera=1;
        soc.Ring=soc.VotesAllowed=soc.Ife0Allowed=soc.MmuClksAllowed=soc.DmaTranslated=true;
        AllowReceiver(soc,true);
        soc.MapBank(true);
        auto io=IoOf(soc);
        std::vector<uint8_t> dma(EPC_RING_SIZE);
        epc_dma d{soc.DmaHost=dma.data(),soc.DmaPhysical=0x100000,1,soc.DmaSize=EPC_RING_SIZE,[](void*,uint32_t) {}};
        epc_live live{};
        epc_core core{};
        auto report=std::make_unique<epc_receiver_report>();
        auto scratch=std::make_unique<epc_smmu>();
        epc_controls ctrl{0,0,0,EPC_CONTINUOUS,0,1,0};
        CHECK(epc_stream_start(&live,&core,&io,1,&d,scratch.get(),report.get())==EPC_OK);
        // Behind the camera's back: a flat picture of the brightness that the test wants
        uint32_t level=225;
        soc.OnFrame=[&] {
            auto* to=dma.data()+(soc.Latched-0x100000);
            const uint32_t v=64+level;
            for (uint32_t i=0;i<2560u*1152;i+=5) { to[i]=to[i+1]=to[i+2]=to[i+3]=static_cast<uint8_t>(v>>2); to[i+4]=static_cast<uint8_t>((v&3)*0x55); }
        };
        const auto until=[&](auto done) { for (int i=0;i<9000 && !done();++i) { soc.Advance(1000); CHECK(epc_stream_step(&live,&ctrl)==EPC_OK); } CHECK(done()); };
        level=150;                                          // the exposure still moves: no sweep yet
        until([&] { return live.Retired==9; });
        CHECK(!live.Search.Phase && live.Isp.Lines*live.GainQ8>0x820u*512);
        level=225;
        until([&] { return live.Search.Phase==1 && live.Search.Position==300; });
        const auto kept=live.Isp;
        const auto gain=live.GainQ8;
        level=dark ? 30 : 100;
        const auto from=live.Retired;
        until([&] { return live.Retired==from+12; });
        CHECK((live.Isp.Lines==kept.Lines && live.GainQ8==gain)==!dark);
        if (!dark) {
            until([&] { return live.Search.Settled!=0; });
            until([&] { return live.GainQ8!=gain || live.Isp.Lines!=kept.Lines; });    // and then it goes on
        }
        epc_stream_stop(&live);
        CHECK(report->Quiet && !report->Teardown.Status);
    }
}
// The polling thread is away for a while: the pictures go on, from the right slots, and never from one that the camera has.
static void Late(unsigned profile)
{
    const unsigned sensor=epc_mode_table[profile].Sensor, gap=epc_mode_table[profile].GapUs, look=epc_mode_table[profile].FrameUs<20000 ? 500 : 1000;
    for (unsigned away : {gap+500,gap*3/2,gap*3}) for (unsigned variant=0;variant<2;++variant) {
        const unsigned phase=variant ? gap/2000 : 0, held=variant ? 1u : 4u;
        Soc soc;
        soc.Phone();
        soc.Stride=sensor==2 ? 2544 : 0;
        soc.Camera=static_cast<int>(sensor);
        if (profile>2) soc.Use(kModes[profile-3]);
        const unsigned stride=soc.SlotStride();
        epc_layout layout;
        epc_layout_of(profile,1,&layout);
        soc.Ring=soc.Late=soc.VotesAllowed=soc.Ife0Allowed=soc.MmuClksAllowed=soc.DmaTranslated=true;
        soc.DoneDelay=variant && look==1000 ? 1500 : 0;
        AllowReceiver(soc,true);
        soc.MapBank(true);
        const Before before(soc);
        auto io=IoOf(soc);
        std::vector<uint8_t> dma(layout.Size);
        epc_dma d{soc.DmaHost=dma.data(),soc.DmaPhysical=0x100000,1,soc.DmaSize=layout.Size,
            [](void* arg,uint32_t slot) { auto& s=*static_cast<Soc*>(arg); s.Tick(); CHECK(s.Latched!=0x120000+slot*s.SlotStride() && s.Pending!=0x120000+slot*s.SlotStride()); }};
        epc_live live{};
        epc_core core{};
        auto report=std::make_unique<epc_receiver_report>();
        auto scratch=std::make_unique<epc_smmu>();
        epc_controls ctrl{200,512,5000,EPC_LOCK,500,1};
        CHECK(epc_stream_start(&live,&core,&io,profile,&d,scratch.get(),report.get())==EPC_OK);
        const auto run=[&](unsigned frames,unsigned limit) {
            const unsigned from=live.Retired;
            uint64_t stamp=live.Timestamp;
            unsigned n=0;
            for (;n<limit && live.Retired<from+frames;++n) {
                soc.Advance(look);
                const auto old=live.Retired;
                const int status=epc_stream_step(&live,&ctrl);
                if (status) printf("away %u phase %u held %u: status %u at 0x%X = 0x%X\n",away,phase,held,core.Failure.Status,core.Failure.Address,core.Failure.Value);
                CHECK(status==EPC_OK);
                if (live.Held<4) CHECK(soc.Latched!=0x120000+live.Held*stride && soc.Pending!=0x120000+live.Held*stride);
                if (old!=live.Retired && live.Latest<4) {
                    CHECK(live.Timestamp>stamp);
                    stamp=live.Timestamp;
                    // One whole frame, and the one of that time
                    const auto* raw=dma.data()+0x20000+live.Latest*stride;
                    unsigned frame=0;
                    for (unsigned k=1;k<=soc.Frames && !frame;++k) if (raw[0]==Soc::FrameByte(k,0) && k+3>=soc.Frames) frame=k;
                    CHECK(frame);
                    for (unsigned i=0;i<epc_format_table[profile].LineBytes;i+=99) CHECK(raw[i]==Soc::FrameByte(frame,i));
                }
            }
            return n;
        };
        CHECK(run(6,400)<400);
        live.Held=held==4 ? 4 : live.Latest;
        const auto pinned=live.Held;
        for (unsigned i=0;i<phase;++i) { soc.Advance(1000); CHECK(epc_stream_step(&live,&ctrl)==EPC_OK); }
        soc.Now+=away;                                      // nobody looks
        soc.Tick();
        if (held==1) {                        // and once more, but only for most of a frame
            CHECK(epc_stream_step(&live,&ctrl)==EPC_OK);
            for (unsigned i=0;i<gap/1000-2;++i) { soc.Now+=1000; soc.Tick(); }
        }
        CHECK(run(8,600)<450);
        CHECK(live.Held==pinned && !live.Resync && live.Gaps);
        live.Held=4;
        epc_stream_stop(&live);
        CHECK(report->Quiet && !report->Teardown.Status && !soc.DmaPossible());
        before.CheckRestored(soc);
    }
}
// Each mode that Select can choose, from the start to a clean stop
static void Modes()
{
    for (unsigned profile : {3u,4u,5u,6u,7u,8u,10u,11u,12u}) {
        const ModeModel& m=kModes[profile-3];
        const auto& mode=epc_mode_table[profile];
        Soc soc;
        soc.Phone();
        soc.Use(m);
        soc.Ring=soc.VotesAllowed=soc.Ife0Allowed=soc.MmuClksAllowed=soc.DmaTranslated=true;
        AllowReceiver(soc,true);
        soc.MapBank(true);
        const Before before(soc);
        auto io=IoOf(soc);
        epc_layout layout;
        epc_layout_of(profile,1,&layout);
        std::vector<uint8_t> dma(layout.Size);
        epc_dma d{soc.DmaHost=dma.data(),soc.DmaPhysical=0x100000,1,soc.DmaSize=layout.Size,
            [](void* arg,uint32_t slot) { auto& s=*static_cast<Soc*>(arg); CHECK(s.Latched!=0x120000+slot*s.SlotStride()); }};
        epc_live live{};
        epc_core core{};
        auto report=std::make_unique<epc_receiver_report>();
        auto scratch=std::make_unique<epc_smmu>();
        epc_controls ctrl{0,0,0,EPC_CONTINUOUS,0,1,0};
        --d.Capacity;
        CHECK(epc_stream_start(&live,&core,&io,profile,&d,scratch.get(),report.get())==EPC_BUFFER_BAD && soc.Writes.empty());
        ++d.Capacity;
        CHECK(epc_stream_start(&live,&core,&io,profile,&d,scratch.get(),report.get())==EPC_OK);
        const unsigned longest=epc_format_table[profile].ExposureMax, first=live.Isp.Lines;
        CHECK(first==(m.Camera==2 ? longest*4/5 : mode.Lines) && first<=longest && soc.Sensor[0x202]*256+soc.Sensor[0x203]==first);
        CHECK(live.Search.Pause==(m.Period<10000 ? 8u : m.Period<20000 ? 4u : 2u));
        const unsigned look=m.Period<20000 ? 500 : 1000;
        const uint64_t start=soc.Now;
        while (live.Retired<5) {
            soc.Advance(look);
            const auto old=live.Retired;
            const int status=epc_stream_step(&live,&ctrl);
            if (status) printf("profile %u: status %u at 0x%X = 0x%X\n",profile,status,core.Failure.Address,core.Failure.Value);
            CHECK(status==EPC_OK && !live.Gaps);
            if (old==live.Retired) continue;
            CHECK(live.Latest==old%4 && live.Isp.Lines<=longest);
            const auto* raw=dma.data()+0x20000+live.Latest*soc.SlotStride();
            for (unsigned i=0;i<epc_format_table[profile].LineBytes;i+=99) CHECK(raw[i]==Soc::FrameByte(old+1,i));
        }
        CHECK(soc.Now-start<12000+9ull*m.Period);
        epc_stream_stop(&live);
        CHECK(report->Quiet && !report->Teardown.Status && report->Profile==profile && !soc.DmaPossible());
        before.CheckRestored(soc);
    }
    epc_live live{};
    epc_core core{};
    auto report=std::make_unique<epc_receiver_report>();
    for (unsigned profile : {9u,13u,14u}) CHECK(epc_stream_start(&live,&core,nullptr,profile,nullptr,nullptr,report.get())==EPC_BAD_REQUEST);   // 50 megapixels: no ring
}
// What has to end the stream still does.
static void Broken()
{
    for (int fault=0;fault<4;++fault) {
        Soc soc;
        soc.Phone();
        soc.Ring=soc.Late=soc.VotesAllowed=soc.Ife0Allowed=soc.MmuClksAllowed=soc.DmaTranslated=true;
        AllowReceiver(soc,true);
        soc.MapBank(true);
        auto io=IoOf(soc);
        std::vector<uint8_t> dma(EPC_RING_SIZE);
        epc_dma d{soc.DmaHost=dma.data(),soc.DmaPhysical=0x100000,1,soc.DmaSize=EPC_RING_SIZE,[](void*,uint32_t) {}};
        epc_live live{};
        epc_core core{};
        auto report=std::make_unique<epc_receiver_report>();
        auto scratch=std::make_unique<epc_smmu>();
        epc_controls ctrl{200,512,5000,EPC_LOCK,500,1};
        CHECK(epc_stream_start(&live,&core,&io,0,&d,scratch.get(),report.get())==EPC_OK);
        int status=EPC_OK;
        for (int i=0;i<200;++i) { soc.Advance(1000); CHECK(epc_stream_step(&live,&ctrl)==EPC_OK); }
        soc.Now+=80000;
        if (fault==0) { soc.Tick(); soc.Csid[0x30]|=EPC_RDI_IRQ_OVERFLOW; }
        if (fault==1) soc.Smmu[0x48]=2;
        if (fault==2) soc.SuppressRup=true;                 // the address never becomes active
        if (fault==3) for (int k=0;k<4;++k) dma[0x20000+k*0x520000+4976640]=1;      // behind the frame
        const uint64_t start=soc.Now;
        for (int i=0;i<4000 && status==EPC_OK;++i) { soc.Advance(1000); status=epc_stream_step(&live,&ctrl); }
        CHECK(status==(fault<2 ? EPC_DMA_ERROR : fault==2 ? EPC_DMA_TIMEOUT : EPC_GUARD_BROKEN) && soc.Now-start<3500000);
        epc_stream_stop(&live);
        CHECK(report->Quiet && !soc.DmaPossible());
        CHECK(report->Teardown.Status==(fault==3 ? static_cast<uint32_t>(EPC_GUARD_BROKEN) : fault==1 ? report->Teardown.Status : 0u));
        CHECK(!Unsafe(report->Quiet!=0,false,0));           // so the camera can be opened again
    }
}
// Every format from the mode that is chosen for it: bands on several threads give the picture of one call, and a sample of its
// pixels is what the slow reference makes of the raw picture.
static std::vector<uint8_t> Noise(unsigned profile)
{
    std::vector<uint8_t> raw(epc_raw_pitch(profile)*epc_format_table[profile].Height);
    uint64_t seed=77+profile;
    for (size_t i=0;i+8<=raw.size();i+=8) { seed=seed*6364136223846793005ull+1442695040888963407ull; const uint64_t v=seed^seed>>29; memcpy(&raw[i],&v,8); }
    return raw;
}
static unsigned ProfileFor(unsigned camera,const Format& f) { Needs n{}; n.Add(f); return epc_profile_of(camera,Select(camera,n)+1); }
static void Threads(unsigned p,const std::vector<uint8_t>& raw,const epc_isp_state& wb,const Format& z,std::vector<uint8_t>& out)
{
    std::atomic<unsigned> next{0};
    std::vector<std::thread> threads;
    for (unsigned k=0;k<kThreads;++k) threads.emplace_back([&] {
        for (unsigned b;(b=next++)<kBands;)
            if (!epc_isp_render_band(p,raw.data(),static_cast<uint32_t>(raw.size()),&wb,0,z.W,z.H,BandStart(z.H,b),BandStart(z.H,b+1),out.data(),Bytes(z),0)) abort();
    });
    for (auto& t : threads) t.join();
}
static void Qsc()
{
    Policy();
    const auto& m=kModes[6];
    CHECK(m.Stock==0 && m.Camera==1 && !epc_mode_table[9].QuadBayer);
    epc_layout layout;
    epc_layout_of(9,0,&layout);
    std::vector<uint8_t> raw(layout.Size);
    epc_qsc cache{};
    for (unsigned test : {0u,3u,1u,2u}) {
        Soc soc;
        soc.Phone();
        soc.Use(m);
        soc.VotesAllowed=soc.Ife0Allowed=soc.MmuClksAllowed=soc.DmaTranslated=true;
        AllowReceiver(soc,true);
        soc.MapBank(true);
        soc.QscFault=test;
        if (test!=3) cache={};
        if (test) soc.LensNack=1; // stop after mode programming on the extra passes
        auto io=IoOf(soc);
        epc_dma d{soc.DmaHost=raw.data(),soc.DmaPhysical=0x100000,1,soc.DmaSize=layout.Size,[](void*,uint32_t){abort();}};
        epc_core core{};
        auto report=std::make_unique<epc_receiver_report>();
        auto scratch=std::make_unique<epc_smmu>();
        epc_still shot{{100,0,4096,4096,4096},512,500,nullptr,nullptr,&cache};
        epc_run_still(&core,&io,1,&shot,&d,scratch.get(),report.get());
        const unsigned valid=(test==0 || test==3) ? 1u : 0u;
        printf("QSC case %u read %u upload %u enable %u model read/upload us %u/%u\n",
               test,soc.QscReads,soc.QscWrites,soc.Sensor.at(0x32D6),cache.ReadUs,cache.UploadUs);
        CHECK(cache.Valid==valid && soc.Sensor.at(0x32D6)==valid);
        CHECK(soc.QscReads==(test==3 ? 0u : 192u) && soc.QscWrites==(valid ? 384u : 0u));
        CHECK(report->Quiet && !report->Teardown.Status && !soc.DmaPossible());
        CHECK(test ? report->Result.Status==EPC_CCI_NACK : GoodStill(*report));
    }
}
static void Stage3()
{
    Policy();
    for (unsigned camera : {1u,2u}) {
        const unsigned p=epc_profile_of(camera,1);
        const auto& m=kModes[p-3];
        CHECK(epc_mode_table[p].QuadBayer==(camera==2 ? 1u : 0u) && m.Stock==0);
        epc_layout layout;
        epc_layout_of(p,0,&layout);
        CHECK(layout.Slots==1 && layout.Size<EPC_POOL_LIMIT && layout.Room==m.Room);
        Soc soc;
        soc.Phone();
        soc.Use(m);
        soc.VotesAllowed=soc.Ife0Allowed=soc.MmuClksAllowed=soc.DmaTranslated=true;
        AllowReceiver(soc,true);
        soc.MapBank(true);
        const Before before(soc);
        auto io=IoOf(soc);
        std::vector<uint8_t> raw(layout.Size);
        epc_dma d{soc.DmaHost=raw.data(),soc.DmaPhysical=0x100000,1,soc.DmaSize=layout.Size,[](void*,uint32_t){abort();}};
        epc_core core{};
        auto report=std::make_unique<epc_receiver_report>();
        auto scratch=std::make_unique<epc_smmu>();
        epc_still shot{};
        epc_qsc cache{};
        if (camera==1) shot.Qsc=&cache;
        shot.Isp={StillLines(camera,p,epc_mode_table[camera].FrameLength/2),0,4096,4096,4096};
        CHECK(StillLines(camera,p,0)==1 && StillLines(camera,p,60000)==epc_format_table[p].ExposureMax);
        CHECK(std::abs(static_cast<int>(shot.Isp.Lines*m.Period/m.FrameLength)-static_cast<int>(epc_mode_table[camera].FrameUs/2))<10);
        shot.GainQ8=8192;
        shot.Dac=500;
        shot.Context=&soc;
        shot.BeforeStream=[](void* arg) {
            auto& s=*static_cast<Soc*>(arg);
            CHECK(!s.Streaming && !s.Sensor[0x104] && !s.LensTimes.empty() && s.Now>=s.LensTimes.back()+20000);
            CHECK(s.Sensor[0x204]*256+s.Sensor[0x205]==epc_gain_code(s.Camera,8192));
        };
        epc_run_still(&core,&io,camera,&shot,&d,scratch.get(),report.get());
        auto& r=*report;
        printf("sensor %u DMA %u frames %u status %u teardown %u quiet %u guards %u/%u\n",
               camera,layout.Size,r.FramesDone,r.Result.Status,r.Teardown.Status,r.Quiet,r.Frame.HeadBad,r.Frame.TailBad);
        if (camera==1) CHECK(cache.Valid && soc.QscReads==192 && soc.QscWrites==384 && soc.Sensor[0x32D6]==1);
        else CHECK(!soc.QscReads && !soc.QscWrites);
        CHECK(GoodStill(r) && r.Af.Parked && !soc.DmaPossible() && soc.Written==2);
        CHECK(soc.Sensor[0x202]*256+soc.Sensor[0x203]==shot.Isp.Lines);
        before.CheckRestored(soc);
        for (auto* fault : {&r.Frame.HeadBad,&r.Frame.TailBad,&r.GateAfter.Bank.Gfsr,&r.Teardown.Status}) {
            *fault=1; CHECK(!GoodStill(r)); *fault=0;
        }
        // The post-shot ring uses its old dimensions, integration and DAC.
        Soc preview;
        preview.Phone();
        preview.Camera=static_cast<int>(camera);
        preview.Stride=epc_raw_pitch(camera);
        preview.Ring=preview.VotesAllowed=preview.Ife0Allowed=preview.MmuClksAllowed=preview.DmaTranslated=true;
        AllowReceiver(preview,true);
        preview.MapBank(true);
        auto resumeIo=IoOf(preview);
        auto resumed=std::make_unique<epc_receiver_report>();
        epc_live live{};
        epc_dma ring{preview.DmaHost=raw.data(),preview.DmaPhysical=0x100000,1,preview.DmaSize=EPC_RING_SIZE,[](void*,uint32_t){}};
        epc_still seed{{123,epc_gain_code(camera,640),5120,4096,7100},640,500,nullptr,nullptr,nullptr};
        CHECK(epc_stream_resume(&live,&core,&resumeIo,camera,&ring,scratch.get(),resumed.get(),&seed)==EPC_OK);
        CHECK(live.GainQ8==640 && live.Isp.Red==5120 && preview.Sensor[0x202]*256+preview.Sensor[0x203]==123);
        epc_controls control{};
        for (int i=0;i<250 && !live.Retired;++i) { preview.Advance(1000); CHECK(epc_stream_step(&live,&control)==EPC_OK); }
        CHECK(live.Retired && resumed->Profile==camera);
        epc_stream_stop(&live);
        CHECK(resumed->Quiet && !resumed->Teardown.Status);
    }
    for (unsigned camera : {0u,1u,2u}) {
        const unsigned p=epc_profile_of(camera,1);
        const auto& m=kModes[p-3];
        CHECK(epc_mode_table[p].QuadBayer==(camera!=1 ? 1u : 0u) && m.Stock==0);
        const epc_isp_state wb{100,32,4096,4096,4096};
        std::vector<uint8_t> raw(m.Pitch*m.Lines);
        const unsigned w=m.Width,h=m.Lines;
        const Format z{static_cast<int>(w),static_cast<int>(h),k30};
        // Red, green, blue, then neutral ramps in both axes. Generate RAW10
        // independently of the driver CFA flag, including the UW pitch pad.
        for (unsigned y=0;y<h;++y) {
            auto* row=raw.data()+y*m.Pitch;
            for (unsigned x=0;x<w;x+=4) {
                auto* q=row+x/4*5;
                q[4]=0;
                for (unsigned j=0;j<4;++j) {
                    const unsigned a=x+j;
                    const unsigned colour=camera==1 ? 2-(a&1)-(y&1) : camera==0 ? 2-((a>>1)&1)-((y>>1)&1) : 1+((a>>1)&1)-((y>>1)&1);
                    const unsigned v=64+(a<3072 ? (colour==a/1024 ? 959u : 0u) : (a%256+y%256));
                    q[j]=static_cast<uint8_t>(v>>2);
                    q[4]|=static_cast<uint8_t>((v&3)<<(2*j));
                }
            }
        }
        std::vector<uint8_t> image(Bytes(z));
        const auto start=std::chrono::steady_clock::now();
        Threads(p,raw,wb,z,image);
        printf("%ux%u NV12 %u ASan 8-thread 16-band %lld us\n",w,h,Bytes(z),
               std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count());
        const unsigned bars[][3]={{82,90,240},{144,54,34},{41,240,110}};
        for (unsigned y=0;y<h;y+=127) for (unsigned x=4;x<3072;x+=2) {
            if (x%1024<4 || x%1024>=1020) continue;
            const auto* b=bars[x/1024];
            const unsigned uv=w*h+y/2*w+x;
            CHECK(image[y*w+x]==b[0] && image[y*w+x+1]==b[0] && image[uv]==b[1] && image[uv+1]==b[2]);
        }
        for (unsigned y=4;y<252;++y) for (unsigned x=3076;x<3324;++x) {
            const unsigned v=x%256+y, c=reference::srgb10[(v*1023+479)/959];
            const unsigned uv=w*h+y/2*w+(x&~1u);
            CHECK(image[y*w+x]==16+((220*c+128)>>8) && image[uv]==128 && image[uv+1]==128);
        }
    }
}

static void Bands()
{
    const epc_isp_state wb{200,32,7521,4096,6654};
    for (const Row& r : kRows) {
        if (r.W>=8000) continue; // covered by Stage3
        const Format z{r.W,r.H,static_cast<unsigned>(IntervalOf(r.Fps))};
        const unsigned p=ProfileFor(r.Camera,z);
        const auto raw=Noise(p);
        const auto& f=epc_format_table[p];
        const uint32_t w=z.W,h=z.H,size=Bytes(z),bytes=static_cast<uint32_t>(raw.size());
        std::vector<uint8_t> whole(size),bands(size);
        CHECK(epc_isp_render_band(p,raw.data(),bytes,&wb,0,w,h,0,h,whole.data(),size,0));
        Threads(p,raw,wb,z,bands);
        CHECK(!memcmp(whole.data(),bands.data(),size));
        const uint32_t cropW=f.Width*h<=f.Height*w ? f.Width : f.Height*w/h, cropH=f.Width*h<=f.Height*w ? f.Width*h/w : f.Height;
        // The scalar reference only implements ordinary Bayer. Stage3 checks both quad phases.
        for (uint32_t k=0;!epc_mode_table[p].QuadBayer && k<300;++k) {
            const uint32_t x=(k*7919)%w, y=(k*104729)%h;
            const uint32_t sx=reference::bounded(((f.Width-cropW)/2&~1u)+(2*x+1)*cropW/(2*w),1,f.Width-2);
            const uint32_t sy=reference::bounded(((f.Height-cropH)/2&~1u)+(2*y+1)*cropH/(2*h),1,f.Height-2);
            const auto rgb=reference::interpolate(raw.data()+sy*epc_raw_pitch(p),epc_raw_pitch(p),sx,sy,r.Camera==2,&wb);
            CHECK(whole[y*w+x]==16+(66*rgb.r+129*rgb.g+25*rgb.b+128)/256);
        }
        // A band writes its own rows and nothing else.
        const uint32_t y0=BandStart(h,3), y1=BandStart(h,4);
        std::vector<uint8_t> one(size),want(size);
        CHECK(epc_isp_render_band(p,raw.data(),bytes,&wb,0,w,h,y0,y1,one.data(),size,0));
        memcpy(&want[y0*w],&whole[y0*w],(y1-y0)*w);
        memcpy(&want[w*h+y0/2*w],&whole[w*h+y0/2*w],(y1-y0)/2*w);
        CHECK(one==want && !epc_isp_render_band(p,raw.data(),bytes,&wb,0,w,h,0,h,whole.data(),size-1,0) && !epc_isp_render_band(p,raw.data(),bytes-1,&wb,0,w,h,0,h,whole.data(),size,0));
    }
}
static void Bench(unsigned camera)
{
    const epc_isp_state wb{200,32,7521,4096,6654};
    const auto median=[](auto run) {
        long long times[5];
        for (auto& t : times) {
            const auto begin=std::chrono::steady_clock::now();
            run();
            t=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-begin).count();
        }
        std::sort(times,times+5);
        return times[2];
    };
    for (const Row& r : kRows) {
        if (r.Camera!=camera) continue;
        if (r.W>=8000) continue; // covered by Stage3
        const Format z{r.W,r.H,static_cast<unsigned>(IntervalOf(r.Fps))};
        const unsigned p=ProfileFor(camera,z);
        const auto raw=Noise(p);
        std::vector<uint8_t> one(Bytes(z)),many(Bytes(z));
        const auto single=median([&] { CHECK(epc_isp_render_band(p,raw.data(),static_cast<uint32_t>(raw.size()),&wb,0,z.W,z.H,0,z.H,one.data(),Bytes(z),0)); });
        const auto parallel=median([&] { Threads(p,raw,wb,z,many); });
        CHECK(one==many);
        printf("camera %u mode %u %4dx%-4d %3u fps, median x64 us: one thread %6lld, eight %6lld\n",camera,epc_mode_table[p].Stock,z.W,z.H,r.Fps,single,parallel);
    }
}
// Mode switch preserves converged AWB, scaled exposure, gain and rear VCM DAC
static void ModeSwitchResume()
{
    const struct { unsigned From, To, Camera, Lines, GainQ8, Red, Blue, Dac; bool InvertAf; } cases[]={
        {3,4,0,600,640,7100,6200,0,false},        // Front 2304x1296 -> 4608x3456 (no VCM, must still preserve AE/AWB!)
        {1,6,1,900,768,6800,5900,500,false},      // Wide 2048x1152 -> 4096x3072
        {2,11,2,1500,512,5600,6400,478,false},    // UW 2032x1536 -> 4080x3072
        {1,6,1,900,768,6800,5900,0,true},         // Wide with Dac=0 and Macro<Infinity must stay at Infinity
    };
    for (const auto& c : cases) {
        Soc soc;
        soc.Phone();
        if (c.InvertAf) { soc.Eeprom[0]=soc.Eeprom[2]=0x123; soc.Eeprom[1]=soc.Eeprom[3]=0x345; }
        soc.Camera=static_cast<int>(c.Camera);
        soc.Use(kModes[c.To-3]);
        soc.Ring=soc.VotesAllowed=soc.Ife0Allowed=soc.MmuClksAllowed=soc.DmaTranslated=true;
        AllowReceiver(soc,true);
        soc.MapBank(true);
        const Before before(soc);
        epc_layout layout;
        epc_layout_of(c.To,1,&layout);
        std::vector<uint8_t> dma(layout.Size);
        auto io=IoOf(soc);
        epc_dma ring{soc.DmaHost=dma.data(),soc.DmaPhysical=0x100000,1,soc.DmaSize=layout.Size,[](void*,uint32_t){}};
        epc_live live{};
        epc_core core{};
        auto report=std::make_unique<epc_receiver_report>();
        auto scratch=std::make_unique<epc_smmu>();
        const unsigned scaled=StillLines(c.From,c.To,c.Lines);
        epc_still seed{{scaled,0,c.Red,4096,c.Blue},c.GainQ8,c.Dac,nullptr,nullptr,nullptr};
        CHECK(epc_stream_resume(&live,&core,&io,c.To,&ring,scratch.get(),report.get(),&seed)==EPC_OK);
        CHECK(live.Isp.Lines==scaled && live.GainQ8==c.GainQ8 && live.Isp.Gain==epc_gain_code(c.Camera,c.GainQ8));
        CHECK(live.Isp.Red==c.Red && live.Isp.Green==4096 && live.Isp.Blue==c.Blue);
        CHECK(soc.Sensor[0x202]*256+soc.Sensor[0x203]==scaled);
        CHECK(soc.Sensor[0x204]*256+soc.Sensor[0x205]==epc_gain_code(c.Camera,c.GainQ8));
        if (c.Camera!=EPC_FRONT && c.Dac) {
            CHECK((report->Flags&EPC_CAPTURE_DAC)!=0 && report->Af.CurrentDac==c.Dac);
        } else {
            CHECK((report->Flags&EPC_CAPTURE_DAC)==0);
            if (c.Camera==EPC_FRONT) CHECK(soc.Lens.empty());
            else CHECK(report->Af.CurrentDac==report->Af.Infinity);
        }
        epc_stream_stop(&live);
        CHECK(report->Quiet && !report->Teardown.Status && !soc.DmaPossible());
        before.CheckRestored(soc);
    }
    // Invalid zero/out-of-range seed fields fall back safely to mode defaults
    Soc soc;
    soc.Phone();
    soc.Camera=0;
    soc.Use(kModes[4-3]);
    soc.Ring=soc.VotesAllowed=soc.Ife0Allowed=soc.MmuClksAllowed=soc.DmaTranslated=true;
    AllowReceiver(soc,true);
    soc.MapBank(true);
    epc_layout layout;
    epc_layout_of(4,1,&layout);
    std::vector<uint8_t> dma(layout.Size);
    auto io=IoOf(soc);
    epc_dma ring{soc.DmaHost=dma.data(),soc.DmaPhysical=0x100000,1,soc.DmaSize=layout.Size,[](void*,uint32_t){}};
    epc_live live{};
    epc_core core{};
    auto report=std::make_unique<epc_receiver_report>();
    auto scratch=std::make_unique<epc_smmu>();
    epc_still bad{{0,0,0,4096,30000},0,0,nullptr,nullptr,nullptr};
    CHECK(epc_stream_resume(&live,&core,&io,4,&ring,scratch.get(),report.get(),&bad)==EPC_OK);
    CHECK(live.Isp.Lines==epc_mode_table[4].Lines && live.GainQ8==512 && live.Isp.Red==4096 && live.Isp.Green==4096 && live.Isp.Blue==4096);
    epc_stream_stop(&live);
    CHECK(report->Quiet && !report->Teardown.Status);
}
// Simulates Windows Camera shutter sequence: converged preview -> FOCUSMODE AUTO / LOCK / CONTINUOUS,
// mode switch snapshot before epc_stream_stop() (af_stop parks CurrentDac at Infinity), and Rebase on new profile.
static void ShutterFocus()
{
    // 1. Converged CONTINUOUS -> AUTO (same scene): must NOT reset Position to 0 (Infinity)
    epc_search a{};
    epc_controls c{0,0,0,EPC_CONTINUOUS,0,1,0};
    for (int i=0;i<90 && !a.Settled;++i) {
        const int d=int(a.Position)-640;
        epc_search_step(&a,&c,1000000-d*d);
    }
    CHECK(a.Settled && a.Phase==EPC_SEARCH_DONE && a.Position==642 && a.Score>999000);
    const auto lockedPos=a.Position, lockedScore=a.Score;
    c.FocusMode=EPC_AUTO; ++c.Serial;
    epc_search_step(&a,&c,lockedScore*8/10);
    CHECK(a.Serial==c.Serial && a.Settled && a.Phase==EPC_SEARCH_DONE && a.Position==lockedPos && a.Score==lockedScore);
    // 2. AUTO -> LOCK -> CONTINUOUS (same scene): stays locked at lockedPos with no reset to 0
    c.FocusMode=EPC_LOCK; ++c.Serial;
    epc_search_step(&a,&c,0);
    CHECK(a.Serial==c.Serial && a.Settled && a.Phase==EPC_SEARCH_DONE && a.Position==lockedPos && a.Score==lockedScore);
    c.FocusMode=EPC_CONTINUOUS; ++c.Serial;
    epc_search_step(&a,&c,lockedScore*9/10);
    CHECK(a.Serial==c.Serial && a.Settled && a.Phase==EPC_SEARCH_DONE && a.Position==lockedPos && a.Score==lockedScore);
    // 3. Cross-profile mode switch with Rebase=1 + AUTO: adopts new profile score without jumping to Infinity
    a.Rebase=1;
    c.FocusMode=EPC_AUTO; ++c.Serial;
    epc_search_step(&a,&c,20000);   // drastically different scale (e.g. binned -> unbinned), must rebase instead of sweeping
    CHECK(!a.Rebase && a.Serial==c.Serial && a.Settled && a.Phase==EPC_SEARCH_DONE && a.Position==lockedPos && a.Score==20000);
    // 4. Genuine scene change on AUTO (no Rebase): must sweep from 0 to re-acquire focus
    c.FocusMode=EPC_AUTO; ++c.Serial;
    epc_search_step(&a,&c,100);
    CHECK(a.Serial==c.Serial && !a.Settled && a.Phase==1 && a.Position==0);
    // 5. Verify af_stop() overwrites CurrentDac with Infinity (proving snapshot must happen BEFORE epc_stream_stop)
    for (unsigned camera : {1u,2u}) {
        const unsigned from=epc_profile_of(camera,0), to=camera==1 ? 6u : 11u;
        const unsigned targetDac=500;
        Soc soc;
        soc.Phone();
        soc.Camera=static_cast<int>(camera);
        soc.Ring=soc.VotesAllowed=soc.Ife0Allowed=soc.MmuClksAllowed=soc.DmaTranslated=true;
        AllowReceiver(soc,true);
        soc.MapBank(true);
        epc_layout layout;
        epc_layout_of(from,1,&layout);
        std::vector<uint8_t> dma(layout.Size);
        auto io=IoOf(soc);
        epc_dma ring{soc.DmaHost=dma.data(),soc.DmaPhysical=0x100000,1,soc.DmaSize=layout.Size,[](void*,uint32_t){}};
        epc_live live{};
        epc_core core{};
        auto report=std::make_unique<epc_receiver_report>();
        auto scratch=std::make_unique<epc_smmu>();
        epc_still pre{{700,0,6800,4096,5900},768,targetDac,nullptr,nullptr,nullptr};
        CHECK(epc_stream_resume(&live,&core,&io,from,&ring,scratch.get(),report.get(),&pre)==EPC_OK);
        CHECK(report->Af.CurrentDac==targetDac);
        const epc_still savedBeforeStop{live.Isp,live.GainQ8,report->Af.CurrentDac,nullptr,nullptr,nullptr};
        epc_stream_stop(&live);
        CHECK(report->Af.Parked && report->Af.CurrentDac==report->Af.Infinity && report->Af.CurrentDac!=targetDac);
        // Resuming the target still profile with savedBeforeStop keeps the converged DAC, not Infinity
        Soc next;
        next.Phone();
        next.Camera=static_cast<int>(camera);
        next.Use(kModes[to-3]);
        next.Ring=next.VotesAllowed=next.Ife0Allowed=next.MmuClksAllowed=next.DmaTranslated=true;
        AllowReceiver(next,true);
        next.MapBank(true);
        epc_layout nextLayout;
        epc_layout_of(to,1,&nextLayout);
        std::vector<uint8_t> nextDma(nextLayout.Size);
        auto nextIo=IoOf(next);
        epc_dma nextRing{next.DmaHost=nextDma.data(),next.DmaPhysical=0x100000,1,next.DmaSize=nextLayout.Size,[](void*,uint32_t){}};
        auto nextReport=std::make_unique<epc_receiver_report>();
        epc_still scaled=savedBeforeStop;
        scaled.Isp.Lines=StillLines(from,to,savedBeforeStop.Isp.Lines);
        CHECK(epc_stream_resume(&live,&core,&nextIo,to,&nextRing,scratch.get(),nextReport.get(),&scaled)==EPC_OK);
        CHECK(nextReport->Af.CurrentDac==targetDac && live.Isp.Red==6800 && live.Isp.Blue==5900);
        epc_stream_stop(&live);
        CHECK(nextReport->Quiet && !nextReport->Teardown.Status);
    }
}
// Without an argument every part but the benchmark, each in a process of its own at the same time.
int main(int argc,char** argv)
{
    static const struct { const char* Name; void (*Run)(); } parts[]={
        {"qsc",Qsc},{"stage3",Stage3},{"resume",ModeSwitchResume},{"shutterfocus",ShutterFocus},{"policy",Policy},{"exposure",Exposure},{"focus",Sharpness},{"sweep",Sweep},{"broken",Broken},{"bands",Bands},
        {"run0",[] { for (unsigned f=0;f<3;++f) Run(0,f); }},{"run1",[] { for (unsigned f=0;f<3;++f) Run(1,f); }},{"run2",[] { for (unsigned f=0;f<3;++f) Run(2,f); }},
        {"modes",Modes},{"late30",[] { Late(0); }},{"late120",[] { Late(8); }},
        {"bench",[] { for (unsigned i=0;i<3;++i) Bench(i); }}};
    if (argc>1) {
        for (const auto& part : parts) if (!strcmp(part.Name,argv[1])) {
            const auto t=std::chrono::steady_clock::now();
            part.Run();
            printf("%s: %d checks, %.1f s\n",part.Name,g_checks,std::chrono::duration<double>(std::chrono::steady_clock::now()-t).count());
            return 0;
        }
        printf("no such part\n");
        return 1;
    }
    std::vector<std::thread> threads;
    std::atomic<int> bad{0};
    for (const auto& part : parts) if (strcmp(part.Name,"bench")) threads.emplace_back([&] {
        const std::string log=std::string(part.Name)+".log";
        const int code=std::system((std::string("\"\"")+argv[0]+"\" "+part.Name+" > "+log+" 2>&1\"").c_str());
        std::ifstream in(log);
        const std::string text((std::istreambuf_iterator<char>(in)),{});
        printf("%s%s",text.c_str(),code ? (std::string("FAIL: ")+part.Name+"\n").c_str() : "");
        if (code) ++bad;
    });
    for (auto& t : threads) t.join();
    printf("avs_test: %s\n",bad ? "FAILED" : "all parts passed");
    return bad ? 1 : 0;
}
