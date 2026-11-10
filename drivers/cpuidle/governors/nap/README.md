# Nap v0.7: how it chooses an idle state

This document has two parts.

- **[Part 1](#part-1-the-idea)** explains, without formulas, what Nap aims
  for and how it gets there. Read it first if you are new to CPU idle
  governors.
- **[Part 2](#part-2-the-model)** gives the model for readers who want the
  details: the objective, the arrival model, the tables, the decision rule,
  and how one design covers Intel and AMD, with its limits.

> Status (2026-12-10, v0.7.0): built for Linux 7.3, 6.18 and 6.12, and run
> on three machines: an AMD Ryzen AI Max+ 395 (Zen 5, `acpi_idle`),
> an Intel Core i5-10210Y (Comet Lake-Y, `intel_idle`) and an
> Intel Coffee Lake Refresh (`intel_idle`). Against `teo` on those
> machines (idle, cyclictest, bursty wakes):
>
> - with a calibration, a user's program waits 2 to 5 times less in
>   `balanced`, at 10 % less to 3 % more power, and 2 to 8 times less in
>   `performance`, at 22 % less to 6 % more power;
> - with the driver's figures alone, it waits from 13 % longer (Zen 5,
>   bursty wakes) to 2.6 times less in `balanced`, at 10 % less to 3 % more
>   power, and from as long (Zen 5) to 5 times less in `performance`, at
>   the same power to 7 % more (31 % more in one load on Comet Lake-Y).

# Part 1: the idea

## What a CPU idle governor decides

When a CPU has nothing to run, it sleeps. It can sleep lightly or deeply:

- a **light** sleep saves little power, but the CPU is back at work almost
  at once;
- a **deep** sleep saves much more, but waking up takes longer (on the
  machines measured, from a few µs up to almost 1 ms), and going to sleep
  and waking up cost energy themselves, so a deep sleep pays only if it
  lasts long enough.

![Light or deep sleep](doc/intro-depth.svg)

*An illustration with round numbers: going into a deep sleep and out of it
costs energy first, so it saves more than a light sleep only if the sleep
lasts long enough.*

The governor chooses the depth every time a CPU goes idle, thousands of
times per second, without knowing how long the idle will last.

## What Nap v0.7 aims for

**Use as little energy as possible, and count the time it takes to wake up
only when a user's program is waiting for that wakeup.**

A slow wakeup matters when a program is waiting: a keystroke, a network
reply, a frame to draw. It does not matter when the wakeup only runs some
kernel housekeeping that nobody waits for. Other governors treat every
wakeup alike. Nap learns, separately for each kind of wakeup, how often a
user's program actually runs right after it, and charges the wakeup delay
only in that proportion.

![The delay counts only when a user's program waits](doc/intro-user.svg)

The price of a delay is set by the power profile, as a weight on the
machine's own scale of energy, so that a profile means the same on a phone
and on a server. At weight 1 a µs of a user's program waiting is worth
what a µs of a wakeup costs the machine. With its driver's figures
alone, that is the trade the driver's own target residencies make. With
a calibration it is 7 µJ for now (M11). `balanced` weighs the wait 3
times that, `performance`, on mains power, 400/7 times, and `powersave`,
on battery, 15/7 times: with a calibration, 7, 133 and 5 µJ per µs. Nap does not promise
to use less power than another governor, or to be faster: the profile sets
the balance between the two, and Nap finds the cheapest choice for that
balance.

## How it gets there

### 1. It watches what wakes the CPU up

Three things end a sleep:

- **the CPU's own timer**: known in advance, nothing to predict;
- **a device interrupt** (network, disk, input, ...);
- **another CPU waking a task** that is to run here.

![What ends a sleep](doc/intro-wakeups.svg)

Only the last two come by surprise, so only those are predicted. Separating
them from the timers was the biggest single improvement in the offline
study.

### 2. It learns how soon the next surprise is likely to come

For each of the two kinds, Nap keeps a record of how long after the last
one the next one came. From that it estimates, for every moment in the
coming idle, how likely the surprise is to arrive then. A small correction
learned online adjusts the estimate with what is known at the start of the
idle (how the last idles ended, how far away the timer is).

### 3. It knows what each choice costs, for every way the idle can end

Nap chooses among a few **plans**. A plan is more than a sleep depth: it can
start shallow and go deeper after a while, or wake briefly at a fixed
interval to keep a deep state from becoming slower to leave the longer it
lasts. The plans and their times are worked out for each machine from its
own costs (Part 2, M5); none is fixed by hand.

For every plan and every time slot, a **table** says what the idle would
cost if it ended in that slot: the energy, and the wakeup delay. The tables
come from one of two places:

- a **calibration** of the machine by the calibration kit, which measures its power
  and its wakeup times. The power counts that a CPU saves much more when its
  neighbours, and finally the whole chip, are asleep too;
- **the idle driver's own figures**, when there is no calibration: each
  state's exit latency and target residency. Nap builds its tables from
  them when it starts, and then learns the real wakeup delays as it runs.
  Nap works on any machine without a calibration.

### 4. It picks the plan with the lowest expected cost

For each plan, Nap weighs the cost in each time slot by the probability of
that slot and adds them up. This is one short sum per plan. It takes the
plan with the lowest total.

![From the prediction to the choice](doc/intro-choice.svg)

*The three steps with Zen 5's calibrated tables, in the balanced profile,
for a CPU whose whole chip is idle and a prediction that the next surprise
comes after 3 ms on average. The figure shows the net gain over plain C1
(the energy saved minus the price of the delay), so here the highest wins.
Most of the probability is between 0.3 and 16 ms, where C3 gains the most.*

![Which plan wins](doc/decision.svg)

*How the best plan changes with how often surprises come (Zen 5, whole chip
idle). Each curve is a plan's expected cost compared with plain C1, and the
band colour shows the winner. Left, the balanced profile: C1 wins until
surprises are about 0.7 ms apart, then C3. Right, the performance profile,
where a µs of delay costs 19 times more: polling before C1 wins only for
the most frequent surprises, then C1 (with "C1, then C3 at 2 ms" about
even with it) up to about 7 ms, and C3 beyond.*

### 5. It avoids being late for the timer

The timer's time is known. So when the plan uses a deep state, Nap can wake
up a little early and wait in the lightest state: the program finds the
CPU ready. The wakeup delay varies, so Nap picks how early from its spread:
waiting costs power, and being late costs the price of the delay, and the
best lead is where the two balance. It wakes early only when that is
cheaper than letting the program wait.

### 6. It learns from every idle

When the idle is over, Nap knows what really happened: when the surprise
came, or that none came before the timer, and how long the wakeup took. It
updates its records, its correction and its table of wakeup delays with
that one observation, at the start of the next idle.

## Where the predicting pays

Look at the figure again. The choice changes only where two curves cross.
Far from a crossing, even a rough prediction picks the same plan. On Zen 5
there are four sleep depths and few crossings: a much better prediction
saved only about 1 µJ per idle. That is why a linear correction is as good
as a small neural network there (M9), and why it is the default.

# Part 2: the model

## M1. What it minimises

For a plan $\pi$ the expected cost of the period is

$$
J(\pi) \;=\; \underbrace{\sum_b p_b\,\Bigl(E_{\pi,b} + \lambda\,u_b\,X_{\pi,b} + \sum_j \lambda\,\nu_j\,XD_{j,\pi,b}\Bigr)}_{\text{an arrival ends the period in bin } b}
\;+\; \underbrace{S\,\Bigl(E_{\pi,h} + \sum_j \lambda\,\nu_j\,XD_{j,\pi,h} + C_T(\pi) + \lambda\,u_T\,TA_{\pi,h}\Bigr)}_{\text{the CPU's own timer ends it at } h}
$$

| symbol | meaning |
|---|---|
| $p_b$ | probability that the first outside arrival comes in time bin $b$ (M4) |
| $S$ | probability that no arrival comes before the CPU's own timer, at $h$ |
| $E, X$ | energy (µJ) and exit latency (µs) of the plan for a period that ends in bin $b$ (M6) |
| $\lambda$ | price of latency: the profile's weight times the tables' unit (M10) |
| $u_b$ | probability that a user task waits for a wakeup in bin $b$ |
| $u_T$ | the same for the timer |
| $\nu_j$ | the rate at which the other CPUs of class $j$ wake user tasks |
| $XD_j$ | the delay this CPU's states add to those wakeups, over the period (M6) |
| $C_T$ | the cost of the exit at the timer, with or without a prewake (M7) |
| $TA$ | the delay after the exit at the timer, learned (M6) |

**Why "a user task waits".** A wakeup that only runs a kernel thread or an
interrupt handler, with no user task behind it, delays nobody the user can
notice. Its exit latency is not worth paying energy for. Nap learns $u$ per
cause of the wakeup (device interrupt, wakeup from another CPU, own timer):
after each wakeup it watches whether the first task to run is a user task
(`sched_switch`), and keeps an average (EWMA, 1/64).

**Why the other CPUs.** A CPU's idle state can slow the others: on
Comet Lake-Y, one CPU in C1E lowers the voltage the cores share, and every
other core's wakeup takes about 50 µs longer. The calibration measures this,
and Nap prices it by how often the others are woken for a user task.

**What v0.6 did instead.** v0.6 minimised energy plus the *avoidable*
latency (the exit latency beyond what the best state for that idle would
have cost), with $\lambda$ adjusted to keep a time budget. v0.7 counts the
whole exit latency, but only where a user task waits.

## M2. The pipeline

```mermaid
flowchart LR
  subgraph learned["learned per CPU"]
    R["renewal hazard<br/>per source, by age<br/>(82 bins)"]
    C["correction<br/>16 inputs → 32 factors<br/>(linear / network / none)"]
    U["user share u<br/>per cause of wakeup"]
  end
  subgraph tab["per class of core"]
    T["tables E, X, TX, TS, XD<br/>plan × bin (× context)"]
    L["exit latency<br/>learned by state,<br/>context, stay"]
  end
  CAL["calibration<br/>or the driver's states"] --> T
  L --> T
  IN["at entry:<br/>ages, timer horizon,<br/>recent history"] --> R
  IN --> C
  R --> H["hazard of each source<br/>r·exp(c)"]
  C --> H
  H --> P["p_b, S<br/>(27 bins)"]
  REG["who else is idle<br/>→ latency context"] --> T
  P --> D["J(π) for each plan<br/>= one dot product each"]
  U --> D
  T --> D
  D --> OUT["plan: state,<br/>promotion, refresh,<br/>prewake, tick"]
```

One idle entry costs one prediction and one dot product of 27 numbers per
plan (at most 12). The model learns from the period that just ended at the
next idle entry, inside the same FPU section: on Zen 5 with AVX-512, about
0.27 µs to plan and 0.22 µs to learn.

## M3. Predicting the next arrival

### Two sources, everything else is censoring

An idle period ends early only when something **from outside** arrives:

- a **device interrupt**, or
- a **wakeup sent by another CPU** (a task woken there to run here).

The CPU's own timer, the tick and the governor's own timer also end periods,
but they are **known in advance**. They are not arrivals to predict. They
*censor* the observation: "no arrival came before time $x$". This is the
classic setting of competing risks with censoring, and it is what makes the
likelihood below exact.

Separating the targets this way was the largest single gain in the offline
study (log-likelihood per period, Zen 5 traces):

| model | nats / period |
|---|---|
| timers counted as arrivals (the usual target) | −2.056 |
| hazard by time since entry | −1.450 |
| renewal, per source, by age since its last arrival | −1.443 |
| renewal × network correction | −1.347 |

A remote wakeup arrives when the other CPU asked for it (`sched_waking`).
If the wakeup moves the task to another CPU (`sched_migrate_task`), the
arrival moves with it.

### The renewal hazard

For each source $s$, the hazard is a function of its **age** $a_s$, the time
since that source last arrived on this CPU. It is piecewise constant over 82
quarter-octave bins (4 µs … 4 s):

$$
r_s(a) \;=\; \frac{n_k + \beta}{t_k + \beta/\bar r}\qquad (a \text{ in bin } k)
$$

where $n_k$ counts arrivals in bin $k$, $t_k$ the time exposed there (µs),
$\bar r$ the mean rate, and $\beta = 0.05$ a weak prior (the posterior mean
under a Gamma prior). Counts are forgotten by 0.998 per period (a half-life
of about 350 periods), so the hazard follows changes of workload.

### The correction

The renewal hazard assumes that each source depends only on its own age. The
correction relaxes that. With 16 inputs $x$ known at entry (per source: age,
mean and spread of its gaps, its share of the last 16 ends, whether it ended
the last period; the previous period's length and end, the timer horizon),
it multiplies the hazard by a factor per source and time bin:

$$
\lambda_s(t) \;=\; r_s(a_s + t)\;\exp\!\bigl(c_s[\text{bin}(t)]\bigr),\qquad
c = f(x),\; c \in \mathbb{R}^{2 \times 16}
$$

$f$ is one of three methods (M9):

| method | $f(x)$ | parameters |
|---|---|---|
| `linear` (default) | $W x + b$, 16-32 | 544 |
| `nn` | $W_2 \tanh(W_1 x + b_1) + b_2$, 16-16-32 | 816 |
| `none` | $0$ (the renewal hazard as it is) | 0 |

### Learning: the censored log-likelihood

A period that ended by an arrival of source $s^*$ at time $x$ scores

$$
\ell \;=\; \log \lambda_{s^*}(x) \;-\; \sum_s \int_0^x \lambda_s(t)\,dt
$$

and a censored period (timer, tick, governor) scores only the second term.
After each period, the renewal counts are updated, and the correction takes
one SGD step on $-\ell$ (learning rate 0.01, a small penalty $10^{-3} c^2$
keeps the correction near zero). The gradient needs only the integrals the
plan already computed, so learning reuses them.

## M4. From the prediction to probabilities per time bin

The planner works on 27 bins: $[0, 32)$ µs, half octaves to 65.5 ms, then
131, 262, 524 ms and 1 s. A period that ends in a bin is costed at the
bin's geometric mean (the first bin's lower edge taken as 1 µs). With $H_b$
the integral of the total hazard over bin $b$ (up to the timer),

$$
S_b = \exp\Bigl(-\sum_{j \le b} H_j\Bigr),\qquad
p_b = S_{b-1} - S_b,\qquad
S = S_{\text{timer}}
$$

$p_b$ is the probability that the first arrival falls in bin $b$, and $S$ the
probability that the timer comes first. The user share of bin $b$ mixes the
two sources by their hazards:
$u_b = (H_{\text{irq},b}\,u_{\text{irq}} + H_{\text{remote},b}\,u_{\text{remote}}) / H_b$.

The same numbers decide the **tick**: Nap stops it only when
$P(\text{no arrival before the tick}) \ge 1/2$.

## M5. States, breakpoints and plans

**States.** Nap plans over the driver's own states, all of them: `acpi_idle`
(POLL, C1, C2, C3) and `intel_idle` (POLL, C1, C1E, C3, C6, C7s, C8, C9,
C10) alike. A state that is disabled or ruled out by PM QoS falls back to
the next shallower usable one.

**Breakpoints.** The states from which a power domain (the core, the LLC,
the package) saves something, as the calibration determines it: C1 and C3
on Zen 5; C1, C1E, C3 and C6 on Comet Lake-Y; C1 on Coffee Lake Refresh, whose firmware
keeps the package from going deeper (there C1E saves only its own CPU's
power). Without a calibration, state 1.

**Plans.** A plan $(k_1, p, k_2, R)$ enters $k_1$, moves to $k_2$ if still idle
at $p$ (one extra wakeup by the governor's timer), and, if $R > 0$, wakes
every $R$ to restart the hardware's dwell. They are generated from the
breakpoints:

- each breakpoint state held;
- POLL, then the first breakpoint at $p$, for each profile's $\lambda$;
- each breakpoint, then the next at $p$;
- the deepest breakpoint, refreshed every $R$, where that pays;
- state 1, and states whose own power saves, and the deepest state.

**When to move deeper** is the ski-rental break-even: leaving $k_1$ for
$k_2$ costs an extra wakeup and $k_2$'s exit instead of $k_1$'s (from POLL,
with the longer exit latency priced at $\lambda$), and $p$ is the time by
which holding $k_2$ would have paid that back. Whatever the length of the
period, the plan then costs at most twice the better of the two states.
**A refresh** is offered with the interval $R$ whose shortened exit, priced
at $\lambda$, gains the most over the wakeups it costs, if any $R$ gains.

| | POLL → first (balanced / performance) | deeper | refresh |
|---|---|---|---|
| Zen 5 | – / 34 µs | C1 → C3 at 2013 µs | C3 every 1024 µs |
| Comet Lake-Y | 29 / 243 µs | C1 → C1E at 8, C1E → C3 at 143, C3 → C6 at 1179 µs | C6 every 512 µs |
| Intel Coffee Lake Refresh | – / 42 µs | (one breakpoint) | C1 every 512 µs |

(A promotion earlier than the first bin's time would be the deeper state
plus a wakeup, so it is left out.)

## M6. The tables: what a plan costs

The energy of an idle period is **not** a sum over CPUs. Power falls in
steps as larger domains go idle (the core, both SMT threads; the LLC; the
package), and each step takes a while to reach. The calibration fits a model
that is linear in terms such as "the package has been at ≥ C3 for longer
than its dwell" to power measured by the calibration kit. Each CPU plans
as though the others will go deep too, so the savings count whatever the
neighbours are doing: waiting for them to be asleep first lets no CPU go
first (Zen 5: 12.66 W idle that way, 11.52 W counting always).

Who else is idle still matters for the **exit latency**: leaving a state
takes longer when the whole package has to wake. At entry Nap counts, per
domain, the CPUs that are idle, and picks one of three latency contexts:
its own core, the core or LLC idle, the package idle.

For each plan $\pi$ and bin $b$ the tables hold:

| table | per | what |
|---|---|---|
| $E$ | plan, bin | energy of a period that ends at the bin's time (µJ) |
| $X$ | context, plan, bin | mean exit latency at an arrival (µs) |
| $TX$, $TS$ | context, plan, bin | mean and deviation of the exit latency at the CPU's timer |
| $XD_j$ | class woken, plan, bin | delay added to the others' wakeups (µs × µs) |
| $TA$ | context, plan, bin | delay after the exit at the timer (learned only) |

**Learned latency.** Every wakeup whose cause has a known time adds its
delay to a cell (state, context, mode, time in the state), per class of
core: at an arrival from another CPU, at the timer, and the time from the
exit until the woken task runs. Every second the cells with enough samples
replace the calibrated (or the driver's) latency in the live tables.

![Cost of each plan by the end of the period](doc/cost-by-end.svg)

*Cost of each plan for a period that ends at a given time by an arrival a
user task waits for, relative to plain C1, with Zen 5's calibrated tables
and the whole package idle. In the balanced profile C3 pays from about 2 ms;
in the performance profile its long exit costs more than it saves up to
about 10 ms, and the refresh, which keeps the exit short, wins between 3
and 8 ms.*

**Without a calibration**, Nap makes the tables from the driver's states
(exit latency $\ell_k$, target residency $r_k$), by the same rules as a
calibration: the driver's figures are read as one. It has one unknown, the
power $c$ of a CPU waking up: a wake costs $w_k = c\,\ell_k$, and each state
saves over the one before what makes the two break even at its target
residency, $P_{k-1} - P_k = c\,(\ell_k - \ell_{k-1}) / r_k$; an extra
wakeup costs as much as state 1's. $c$ is the tables' unit: every energy
scales with it, and the profiles' weights price the wait in it, so the
driver's figures alone decide, on a phone as on a server. At weight 1
the driver's residencies are where a deeper state pays, a µs of the
user's wait counting as much as a µs of exit. The driver's exit latency
is a bound, so the delay is taken as uniform below it, and a wake ahead
of a timer pays for its lead. The plans: state 1; POLL then state 1, at
the break-even with each profile's weight; each further state that
saves. The kernel's
tables and those the calibration tools make from the same figures agree
to float rounding. The tables
say which states they were made for, and Nap refuses tables made for other
states.

## M7. The decision

The tables do not depend on the prediction or on $\lambda$, so they are made
once. At each idle entry Nap computes $p_b$, $S$ and $u_b$, and for each
plan one dot product over 27 bins gives $J(\pi)$. It takes the least; a tie
within 0.01 µJ goes to the simpler plan.

**The prewake.** At the timer, the exit latency $X$ (mean $TX$, deviation
$TS$) is late at $\lambda u_T$ per µs, unless the CPU leaves the state a lead
$l$ early and polls what is left, at $P_{\text{poll}}$ per µs:

$$
\text{cost}(l) \;=\; P_{\text{poll}}\,\mathbb{E}[(l - X)^+] \;+\; \lambda u_T\,\mathbb{E}[(X - l)^+]
$$

The best lead is the quantile where $P(X > l) = P_{\text{poll}}/(P_{\text{poll}} + \lambda u_T)$:
$l = TX + z\,TS$ with $\Phi(z) = \lambda u_T / (P_{\text{poll}} + \lambda u_T)$, for a
normal $X$. Its cost there is $(P_{\text{poll}} + \lambda u_T)\,\varphi(z)\,TS$;
without a prewake it is $\lambda u_T\,TX$. $C_T$ is the cheaper, and the plan
prewakes when that is the first.

**Where accuracy matters.** Let $q$ be the true distribution of the end and
$\hat q$ the predicted one. The plan chosen is
$\hat\pi = \arg\min_\pi J_{\hat q}(\pi)$, and what the error costs is the regret

$$
J_q(\hat\pi) - \min_\pi J_q(\pi) \;\ge\; 0 ,
$$

which is zero unless the error moves $\hat q$ across a boundary where two
plans cost the same. Since $J$ is linear in $q$, the regions where one plan
wins are convex polytopes in the simplex of distributions, and the regret
grows only with the distance by which $\hat q$ has crossed into the wrong
region. With few plans the boundaries are few. That is why a much better
prediction (+0.1 nats per period) bought only about 1 µJ per period on
Zen 5 (M9).

**The stages of a plan.** A promotion or a refresh arms the governor's
timer; for POLL, the POLL time limit does the same at no cost. A prewake
arms the governor's timer the lead before the CPU's timer. A wakeup that
runs nothing (the tick, the governor's timer, a spurious interrupt)
continues the same period; a task that runs ends it.

**The quick path.** When the last three idle periods were all shorter than
20 µs, the planner would cost more than the idle saves: Nap polls for twice
the longest of them, and plans properly every 256th time.

## M8. One design for Intel and AMD

Nothing in the governor names a vendor. What differs between machines comes
in through four interfaces, each read the same way on both:

| | Intel | AMD | how Nap uses it |
|---|---|---|---|
| idle states | `intel_idle`: POLL … C10 | `acpi_idle`: POLL, C1–C3 | planned over all of them; the tables carry each state's exit latency |
| power domains | core (SMT), package | core (SMT), CCD/CCX (LLC), package | the topology's sibling and LLC masks; counts of idle CPUs per domain |
| kinds of core | hybrid: CPUID 0x1a (type, native model) | heterogeneous: CPUID 0x80000026 EBX (type, native mode) | one class per core type, its own learned latency and tables |
| energy (calibration) | RAPL package counter | SMU socket power (amdgpu `PPT`) | the kit's power samples; only differences between plans matter |

- **Classes of core.** A class is a core type as the processor reports it,
  on a hybrid processor only, with whether the CPU shares CPU 0's
  last-level cache (Meteor Lake's low-power E-cores are E-cores on an island
  of their own). Every core of a processor that is not hybrid is one class,
  however many caches they share: an LLC is a power domain, not a kind of
  core. At most 3 classes.
- **Domains.** Every domain's saving counts whoever else is idle (each CPU
  plans as though the others go deep too). Who else is idle sets only the
  exit latency's context: the package (all others idle), the core (the
  SMT sibling idle, or none), or the CPU's own.
- **Why AMD needs PPT.** AMD's RAPL counter is a model, wrong in the aligned
  ~1.7 ms windows the kit uses; the SMU's socket power is measured.
- **What the kit found.** Zen 5: C3 is the package's state, and a package
  wake costs ~1.4 mJ after more than 2 ms. Comet Lake-Y: four states save
  in some domain, a deep state's exit grows with the stay (hence the
  refresh of C6), and one CPU in C1E slows the others' wakeups by ~50 µs.
  Coffee Lake Refresh: the firmware stops the package at PC1, so beyond C1 only C1E's own
  CPU power saves.

## M9. The correction: linear, network or none

The three methods, replayed through the same code as the kernel calls it
(Zen 5 traces: 3.55 M periods, 1.06 M scored; tables made from the same
constants as the scorer):

| | cost / period | user wait / period | log-likelihood | plan + learn |
|---|---|---|---|---|
| network | −286.7 µJ | 0.381 µs | −1.329 | 408 + 262 ns |
| linear | −286.7 µJ | 0.382 µs | −1.331 | 347 + 176 ns |
| renewal only | −285.7 µJ | 0.401 µs | −1.429 | 281 + 139 ns |
| (state the trace chose) | −282.4 µJ | 0.555 µs | | |

![The correction methods](doc/correction.svg)

- The linear correction does what the network does on these traces: the
  same cost, the same latency, and nearly the same likelihood.
- Either correction saves about 1 µJ per period against renewal only, and
  cuts the user wait by 5 %.
- The network adds about 250 ns per period to renewal only, the linear
  correction about 100 ns. At 3 to 5 W for an awake core, the network's
  time costs about what it saves; the linear correction is the better buy,
  and the default.

## M10. Tunables

Under `/sys/devices/system/cpu/nap/`:

| file | default | meaning |
|---|---|---|
| `power_profile` | `auto` | `performance`, `balanced`, `powersave` or `auto`: performance on mains power, powersave on battery, following the power supplies (no supply device, as on a desktop: mains) |
| `power_profile_active` | | the profile in use, read only |
| `latency_weight_performance_milli` | 57143 | the weight of `performance` × 1000: $\lambda$ is the weight times the tables' unit (the driver's own scale; 7/3 W for a calibration) |
| `latency_weight_balanced_milli` | 3000 | the weight of `balanced` |
| `latency_weight_powersave_milli` | 2143 | the weight of `powersave` |
| `latency_weight_milli` | | the weight in use, read only |
| `correction` | `linear` | `linear`, `nn` or `none`; each keeps what it learned |
| `learning_rate_micro` | 10000 | learning rate of the correction × 10⁶ |
| `learn` | 1 | 0 freezes the correction |
| `learn_latency` | 1 | 0 keeps the tables' exit latency as loaded |
| `prewake` | 1 | 0 never leaves a state before the timer |
| `plan_mask` | all | the plans the planner may choose, one bit each |
| `tables` | from the driver | the calibrated tables as raw bytes, as the calibration tools write them: one for every class, then optionally one per class |
| `structure` | | states, breakpoints, plans, classes and where their tables came from |
| `latency` | | the learned exit latency per class, state, context and stay |
| `max_simd`, `simd` | highest passing | `scalar`, `sse2`, `avx2`, `avx512`; each is checked at boot against the scalar reference |
| `stats` | | periods, ends by cause, latency contexts, plans, prewakes, promotions, refreshes, tick stops, log-likelihoods |

## M11. Limits

- **Without a calibration the energy is a model of the driver's figures.**
  The driver's target residencies are its vendor's break-even times; the
  real powers and the savings of the shared domains are unknown until the
  machine is calibrated. The exit latency is learned either way.
- **A calibration's scale is set by hand.** The driver's tables price the
  wait on the driver's own scale; a calibration measures energy in µJ and
  prices the wait at 7/3 W per unit of weight, a hyperparameter that
  gives the three machines calibrated so far the prices they were tuned
  at. A measured scale would need POLL's power from every calibration.
- **The user share is approximate.** A wakeup whose first task is a kernel
  thread (kworker, softirq) counts as "no user task waited", even when a
  user task is woken by it later. Network and storage completion take this
  path. PM QoS latency limits are always honoured.
- **The domain counts follow CPU hotplug late.** A CPU taken offline is
  counted as busy, so its domain looks awake: the error is on the safe side
  (a shallower latency context).
- **The replay keeps the neighbours as recorded**: one CPU's choice does not
  change the other CPUs or the arrivals.

## M12. Files

| part | file |
|---|---|
| arrival model, correction, learning, planner, tables from the driver (FPU side) | `nap_fpu_impl.h`, `nap_fpu.c`, and one `nap_fpu_*.c` per SIMD level |
| periods, causes, latency contexts, classes, learned latency, timers, sysfs | `nap.c`, `nap.h` |
| the boot check of each SIMD level against the scalar reference | `nap_selftest.h` |
| figures of this document | `doc/*.svg` |

The calibration kit, the tools that make calibrated tables from it, the
replay of recorded idle periods and the figures' script are not part of
the kernel tree.
