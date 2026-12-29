#pragma once
/*
 * Which display GHOSTLIGHT is presented on.
 *
 * GHOSTLIGHT is a TV app that moves into the headset by itself. This is the
 * whole decision and nothing else: it reads one sample per frame and says when
 * to start or stop the headset session and who owns the picture. The caller
 * performs the work (app_presenter.cpp) and reports what really happened.
 *
 *   Tv        the TV shows the library or the film. No headset session.
 *   Entering  the headset is on a head and its session runs, but no placed
 *             stereo pair has been accepted yet. The TV keeps its last picture.
 *   Headset   the headset consumed a coherent, placed stereo pair.
 *
 * Going in needs a steady wear reading, never a cable, a blink or one sample.
 * Coming out needs a steady removal, never a sensor dropout, a system screen
 * or lost tracking. An unreadable sensor is not a removal; only a long silence
 * (the cable pulled, the headset switched off) gives the picture back.
 */

namespace presentation {

enum class Preference { Automatic = 0, Tv = 1 };
enum class Owner { Tv, Entering, Headset };

/* Seconds. */
constexpr double kWearFor = 0.4;       /* steady "worn" before the session starts */
constexpr double kRemovedFor = 2.0;    /* the same two seconds that pause a film */
constexpr double kSilentFor = 10.0;    /* no wear reading at all */
constexpr double kRetryAfter = 5.0;    /* a session that would not start */
constexpr double kEnterLimit = 25.0;   /* a session that starts but never shows a pair, with no system screen up */
constexpr double kGap = 0.75;          /* a suspended loop proves nothing about the time between */

struct Sample {
    double now = 0;
    bool supported = false;       /* the headset libraries were bound */
    int worn = -1;                /* 1 worn, 0 not worn, -1 no reading */
    bool session = false;         /* the headset session is running */
    bool stereo = false;          /* a placed stereo pair was accepted since the last tick */
    Preference preference = Preference::Automatic;
    bool system = false;          /* a screen of the console covers ours in the headset */
};

struct Decision {
    Owner owner = Owner::Tv;
    bool start = false;           /* start the headset session now */
    bool stop = false;            /* leave it: paint the TV first, then stop */
    bool changed = false;         /* the owner differs from the previous tick */
};

class Director {
public:
    Owner owner() const { return owner_; }
    bool on_tv() const { return owner_ == Owner::Tv; }
    /* Worn, and the session starts within moments: nothing worth watching should begin on the TV now. */
    bool approaching() const { return on_tv() && worn_since_ >= 0 && last_ - worn_since_ < kWearFor; }

    Decision step(const Sample &in)
    {
        const Owner before = owner_;
        if (last_ >= 0 && (in.now < last_ || in.now - last_ > kGap)) worn_since_ = off_since_ = silent_since_ = -1;
        last_ = in.now;
        observe(in);

        Decision out;
        const bool wanted = wants(in);
        if (off_since_ >= 0 && in.now - off_since_ >= kRemovedFor) {
            failures_ = timeouts_ = 0;          /* put on again: a fresh try, at once */
            retry_at_ = 0;
        }
        if (!in.session) {
            /* Nothing runs: whatever the owner was, the TV has the picture. */
            owner_ = Owner::Tv;
            if (wanted && in.now >= retry_at_) out.start = true;
        } else if (!wanted) {
            out.stop = true;
        } else if (owner_ != Owner::Headset) {
            if (owner_ == Owner::Tv) {
                owner_ = Owner::Entering;
                entered_ = in.now;
            }
            /* The console asks for the room scan or the play area here, and that
             * takes as long as the viewer needs. Ending the session under it
             * cancels the setup, and the headset switches itself off. */
            if (in.system) entered_ = in.now;
            if (in.stereo) {
                owner_ = Owner::Headset;
                timeouts_ = 0;
            } else if (in.now - entered_ > kEnterLimit) {
                /* Worn, but nothing usable arrives: the TV is worth more. */
                retry_at_ = in.now + kEnterLimit * (1 << timeouts_);
                if (timeouts_ < 4) ++timeouts_;
                out.stop = true;
            }
        }
        out.owner = owner_;
        out.changed = owner_ != before;
        return out;
    }

    /* The outcome of a start or stop asked for by step(). */
    void started(double now, bool ok)
    {
        if (ok) {
            owner_ = Owner::Entering;
            entered_ = now;
            failures_ = 0;
        } else {
            /* Each try interrupts the TV's picture: rarer while it keeps failing. */
            retry_at_ = now + kRetryAfter * (1 << failures_);
            if (failures_ < 4) ++failures_;
        }
    }
    void stopped() { owner_ = Owner::Tv; }

private:
    void observe(const Sample &in)
    {
        if (in.worn == 1) {
            if (worn_since_ < 0) worn_since_ = in.now;
            off_since_ = silent_since_ = -1;
        } else if (in.worn == 0) {
            if (off_since_ < 0) off_since_ = in.now;
            worn_since_ = silent_since_ = -1;
        } else {
            if (silent_since_ < 0) silent_since_ = in.now;
            worn_since_ = off_since_ = -1;
        }
    }

    bool wants(const Sample &in) const
    {
        if (!in.supported || in.preference == Preference::Tv) return false;
        if (!in.session) return worn_since_ >= 0 && in.now - worn_since_ >= kWearFor;
        if (off_since_ >= 0 && in.now - off_since_ >= kRemovedFor) return false;
        if (silent_since_ >= 0 && in.now - silent_since_ >= kSilentFor) return false;
        return true;
    }

    Owner owner_ = Owner::Tv;
    int failures_ = 0, timeouts_ = 0;
    double last_ = -1, entered_ = 0, retry_at_ = 0;
    double worn_since_ = -1, off_since_ = -1, silent_since_ = -1;
};

}  // namespace presentation
