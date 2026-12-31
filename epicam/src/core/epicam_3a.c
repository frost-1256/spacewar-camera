// SPDX-License-Identifier: MIT
// Included in receiver. Only the poller touches CCI.
uint32_t epc_gain_code(uint32_t sensor, uint32_t q8)
{
    // QTech modules: IMX471 @3930, IMX766 @3A2C, S5KJN1 @3960.
    // Truncation matches FCVTZU. 16x front, 32x rear.
    const uint32_t base = sensor == EPC_WIDE ? 16384u : 1024u;
    q8 = bounded(q8,256,EPC_LIVE_GAIN_MAX(sensor));
    return sensor == EPC_UW ? q8/8 : (base*(q8-256))/q8;
}

static int write_pair(struct receiver* r, uint16_t reg, uint32_t value)
{
    struct epc_sensor_register pair[] = {{reg,(uint16_t)value,2,0,0},{(uint16_t)(reg+1),(uint16_t)(value&255),1,0,0}};
    if (r->Core->Sensor == EPC_UW) return write_sensor(r,pair,1);
    pair[0].Bytes = 1;
    pair[0].Value >>= 8;
    return write_sensor(r,pair,2);
}

static int integrate(struct receiver* r, const struct epc_isp_state* next)
{
    struct epc_sensor_register hold = {0x0104,1,1,0,0};
    int status = write_sensor(r,&hold,1), release;
    if (status == EPC_OK) status = write_pair(r,0x0202,next->Lines);
    if (status == EPC_OK) status = write_pair(r,0x0204,next->Gain);
    hold.Value = 0;
    release = epc_cci_write(r->Core,&r->Out->Sensor,&hold);
    return status == EPC_OK ? release : status;
}

// Three passes in normalized lens coordinates, each around the best position of the one before and from its lower end, so that
// the lens always comes from the same side. The frames right after each move are not looked at. A pass only compares its own scores:
// it starts with the best position of the last one among its candidates.
void epc_search_step(struct epc_search* a, const struct epc_controls* c, uint32_t score)
{
    static const uint32_t steps[EPC_SEARCH_DONE] = {0, 100, 25, 8}, reach[EPC_SEARCH_DONE] = {0, 0, 100, 24};
    if (a->Rebase) {
        a->Rebase = 0;
        if (a->Phase == EPC_SEARCH_DONE && a->Settled && score) {
            a->Score = score;
            a->Changed = 0;
        }
    }
    if (c->Serial != a->Serial || !a->Phase) {
        if (c->Serial != a->Serial && a->Phase && c->FocusMode == EPC_LOCK) {
            a->Serial = c->Serial;
            a->Settled = 1;
            a->Wait = a->Changed = 0;
            return;
        }
        if (c->Serial != a->Serial && a->Phase == EPC_SEARCH_DONE && a->Settled && a->Score &&
            (c->FocusMode == EPC_AUTO || c->FocusMode == EPC_CONTINUOUS) &&
            (score > a->Score ? score - a->Score : a->Score - score) <= a->Score / 2 + 32) {
            a->Serial = c->Serial;
            a->Wait = a->Changed = 0;
            return;
        }
        a->Serial = c->Serial;
        a->Phase = 1;
        a->End = 1000;
        a->Score = a->Best = a->Changed = a->Settled = 0;
        if (c->FocusMode != EPC_LOCK) a->Position = c->FocusMode == EPC_MANUAL ? bounded(c->Focus,0,1000) : 0;
        a->Wait = a->Pause ? a->Pause : 2;
        return;
    }
    if (a->Wait) { --a->Wait; return; }
    if (c->FocusMode == EPC_MANUAL || c->FocusMode == EPC_LOCK || a->Phase == EPC_SEARCH_DONE) {
        a->Settled = 1;
        if (c->FocusMode == EPC_CONTINUOUS) {
            const uint32_t diff = score>a->Score ? score-a->Score : a->Score-score;
            a->Changed = diff > a->Score/2+32 ? a->Changed+1 : 0;           // the score is a square: a quarter of the contrast
            if (a->Changed >= 6) a->Phase = 0;
        }
        return;
    }
    if (score > a->Score) { a->Score = score; a->Best = a->Position; }
    if (a->Position < a->End) a->Position = bounded(a->Position+steps[a->Phase],0,a->End);
    else if (++a->Phase == EPC_SEARCH_DONE) a->Position = a->Best;
    else {
        a->Position = a->Best > reach[a->Phase] ? a->Best-reach[a->Phase] : 0;
        a->End = bounded(a->Best+reach[a->Phase],0,1000);
        a->Score = 0;
    }
    a->Wait = a->Pause ? a->Pause : 2;
}

// Sharpness of the middle 40 percent in both directions: squared differences of neighboring green pixels in units of the
// squared brightness, so that it does not depend on the exposure.
uint32_t epc_focus_score(uint32_t profile, const uint8_t* raw)
{
    const struct epc_format* f = &epc_format_table[profile];
    const uint32_t pitch = epc_raw_pitch(profile), green = epc_mode_table[profile].Sensor != EPC_UW;
    uint64_t energy = 0, sum = 0, mean, score;
    uint32_t x,y,n = 0;
    for (y=(f->Height*3/10)&~1u; y<f->Height*7/10; y+=6) {
        const uint8_t* row = raw+y*pitch;
        for (x=(f->Width*3/10)&~1u; x<f->Width*7/10; x+=6) {
            const int g = (int)linear10(row,x+green);
            const int h = g-(int)linear10(row,x+green+2), v = g-(int)linear10(row+2*pitch,x+green);
            energy += (uint32_t)(h*h+v*v);
            sum += (uint32_t)g;
            ++n;
        }
    }
    mean = sum/n < 8 ? 8 : sum/n;
    score = (energy<<20)/(n*mean*mean);
    return score > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)score;
}

// A write while frame N is looked at shows in the pixels of frame N + 3 at the latest: frame N + 1 is being exposed already, and
// the sensor takes the new values over two frames after the group hold. The two frames in between still have the old exposure.
#define EPC_AE_DELAY    2u
#define AE_TARGET       225u
#define AE_START_LOW    192u                    // leaves the comfort zone: adjust
#define AE_START_HIGH   260u
#define AE_STOP_LOW     208u                    // well inside: leave it alone
#define AE_STOP_HIGH    244u

// Half of the way to the target, 0.65 to 1.65 times, in Q8.
static uint32_t ae_factor(uint32_t y) { return bounded((256u + AE_TARGET * 256u / (y < 4 ? 4 : y)) / 2, 166, 422); }

// Moves the product of exposure time and gain. Brighter: time first, then gain. Darker: gain first, then time. So both never
// move against each other, apart from what makes up for whole lines. Manual values are taken over at once.
int epc_live_ae(uint32_t profile, uint32_t y, const struct epc_controls* c, struct epc_live* s)
{
    const uint32_t sensor = epc_mode_table[profile].Sensor;
    const uint32_t maxLines = epc_format_table[profile].ExposureMax, maxGain = EPC_LIVE_GAIN_MAX(sensor);
    const uint32_t oldLines = s->Isp.Lines, oldGain = s->Isp.Gain;
    uint32_t lines = c->Lines ? bounded(c->Lines, 1, maxLines) : s->Isp.Lines;
    uint32_t gain = c->GainQ8 ? bounded(c->GainQ8, 256, maxGain) : s->GainQ8;
    if (s->AeWait) {
        --s->AeWait;
        return 0;
    }
    if (y < AE_START_LOW || y > AE_START_HIGH) s->AeActive = 1;
    else if (y >= AE_STOP_LOW && y <= AE_STOP_HIGH) s->AeActive = 0;
    if (s->AeActive) {
        const uint32_t factor = ae_factor(y);
        const uint64_t total = ((uint64_t)lines * gain * factor + 128) >> 8;
        if (factor > 256) {
            if (!c->Lines) lines = bounded((uint32_t)(total / gain), lines, maxLines);
            if (!c->GainQ8) gain = bounded((uint32_t)((total + lines / 2) / lines), gain, maxGain);
        } else {
            if (!c->GainQ8) gain = bounded((uint32_t)((total + lines / 2) / lines), 256, gain);
            if (!c->Lines && (c->GainQ8 || gain == 256)) {
                lines = bounded((uint32_t)(total / gain), 1, lines);
                if (!c->GainQ8) gain = bounded((uint32_t)((total + lines / 2) / lines), 256, maxGain);
            }
        }
    }
    s->GainQ8 = gain;
    s->Isp.Lines = lines;
    s->Isp.Gain = epc_gain_code(sensor, gain);
    if (lines == oldLines && s->Isp.Gain == oldGain) return 0;
    s->AeWait = EPC_AE_DELAY;
    return 1;
}

static uint32_t live_gain(uint32_t current, uint32_t green, uint32_t level)
{
    const uint32_t goal = bounded(green * 4096u / level, 2048, 16384);
    return (goal > current ? goal - current : current - goal) < 48 ? current : smooth_gain(current, green, level);
}

// Only from frames whose exposure has settled, and which are neither black nor clipped.
void epc_live_awb(const struct epc_meter* neutral, struct epc_live* s)
{
    if (s->AeWait || neutral->Y < 16 || neutral->Y > 850 || !neutral->R || !neutral->G || !neutral->B) return;
    s->Isp.Red = live_gain(s->Isp.Red, neutral->G, neutral->R);
    s->Isp.Blue = live_gain(s->Isp.Blue, neutral->G, neutral->B);
}

static int adapt(struct epc_live* s, const struct epc_controls* c, const uint8_t* raw)
{
    struct receiver* r = &s->Rx;
    const uint32_t sensor = r->Core->Sensor, profile = r->Core->Profile, pitch = epc_raw_pitch(profile);
    const struct epc_format* f = &epc_format_table[profile];
    const unsigned step = epc_mode_table[profile].QuadBayer ? 2u : 1u;
    struct epc_meter neutral = {0};
    uint32_t x,y,n=0;
    const int automatic = c->FocusMode==EPC_AUTO || c->FocusMode==EPC_CONTINUOUS;
    const int sweep = sensor!=EPC_FRONT && r->Out->Af.Valid && automatic && s->Search.Phase && !s->Search.Settled;
    int status, settled;
    epc_isp_meter(profile,raw,&s->Meter);
    if (c->Freeze) {
        s->AeWait = EPC_AE_DELAY;                       // the last frames with flash light still are on their way
        return EPC_OK;
    }
    for (y=f->Height/4; y<f->Height*3/4; y+=12) {
        const uint8_t* row = raw+y*pitch;
        for (x=f->Width/4; x<f->Width*3/4; x+=12) {
            const unsigned p = x+step*(sensor!=EPC_UW);
            const uint32_t g = linear10(row,p);
            const uint32_t red = linear10(row+pitch*step,p), b = linear10(row,x+step*(sensor==EPC_UW));
            if (g>12 && g<920 && red<920 && b<920 && red*3>=g && b*3>=g && red<=2*g && b<=2*g) {
                neutral.R+=red; neutral.G+=g; neutral.B+=b; ++n;
            }
        }
    }
    if (n>=32) { neutral.R/=n; neutral.G/=n; neutral.B/=n; }
    else neutral.R = neutral.G = neutral.B = 0;
    neutral.Y = s->Meter.Y;
    settled = !s->AeWait;
    // The brightness stands still during a sweep, unless there is next to nothing to see.
    if (sweep && !c->Lines && !c->GainQ8 && neutral.Y>=80 && neutral.Y<=500) {
        if (s->AeWait) --s->AeWait;
    } else if (epc_live_ae(profile,neutral.Y,c,s)) {
        status = integrate(r,&s->Isp);
        if (status != EPC_OK) return status;
    }
    if (c->Kelvin) {
        const uint32_t k = bounded(c->Kelvin,2500,8000);
        s->Isp.Red = 4096+(k-2500)*4096/5500;
        s->Isp.Blue = 4096+(8000-k)*6144/5500;
    } else if (settled && (!s->Search.Phase || s->Search.Settled)) epc_live_awb(&neutral,s);
    if (sensor!=EPC_FRONT && r->Out->Af.Valid) {
        struct epc_af* af = &r->Out->Af;
        if (c->FocusMode==EPC_CONTINUOUS && s->Retired<5) return EPC_OK;
        // An automatic search begins when the exposure has stopped moving, and waits if it has to move again.
        if (automatic && (!settled || s->AeWait)) return EPC_OK;
        epc_search_step(&s->Search,c,epc_focus_score(profile,raw));
        af->TargetDac = epc_focus_target(af->Infinity,af->Macro,s->Search.Position,0);
        if (af->CurrentDac!=af->TargetDac) return af_position(r->Core,r->Out,af->TargetDac);
    }
    return EPC_OK;
}

