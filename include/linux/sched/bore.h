#ifndef _KERNEL_SCHED_BORE_H
#define _KERNEL_SCHED_BORE_H

#include <linux/sched.h>
#include <linux/version.h>
#include <linux/sched/cputime.h>
#include <linux/atomic.h>
#include <linux/list.h>
#include <linux/rcupdate.h>
#include <linux/jump_label.h>

#define SCHED_BORE_AUTHOR   "Masahito Suzuki"
#define SCHED_BORE_PROGNAME "BORE CPU Scheduler modification"

#define SCHED_BORE_VERSION  "7.1.0"

extern u8   __read_mostly sched_bore;
DECLARE_STATIC_KEY_TRUE(sched_bore_key);
extern u8   __read_mostly sched_burst_inherit_type;
extern u8   __read_mostly sched_burst_smoothness;
extern u8   __read_mostly sched_burst_penalty_offset;
extern uint __read_mostly sched_burst_penalty_scale;
extern uint __read_mostly sched_burst_cache_lifetime;
extern u8   __read_mostly sched_burst_protect_slice_lv;

extern uint __read_mostly sched_credit_cap_us;
DECLARE_STATIC_KEY_FALSE(sched_credit_key);

DECLARE_STATIC_KEY_TRUE(sched_burst_protect_slice_cond_key);
DECLARE_STATIC_KEY_FALSE(sched_burst_protect_slice_prefer_key);

static inline u8 bore_score(struct task_struct *p)
{ return p->bore.penalty >> 8; }

extern u8   bore_prio(struct task_struct *p);
extern void bore_load_weight(int prio, struct load_weight *lw);

extern void bore_init(void);
extern void bore_fork(struct task_struct *p, struct task_struct *parent,
		      u64 clone_flags, u64 now);
extern void bore_run(struct task_struct *p, u64 delta_exec);
extern void bore_sleep(struct task_struct *p, int flags, u64 now);
extern void bore_wake(struct task_struct *p);
extern void bore_yield(struct task_struct *p);
extern void bore_switched_to_fair(struct task_struct *p);

static inline void bore_futex_wait(bool waiting)
{ current->bore.futex_waiting = waiting; }

static inline bool bore_futex_waiting(struct task_struct *p)
{ return p->bore.futex_waiting; }

#if LINUX_VERSION_CODE >= KERNEL_VERSION(7, 3, 0)
/*
 * v7.3 split the old reweight_entity() into reweight_entity() (raw se->load
 * plus PELT) and reweight_eevdf() (the flattened EEVDF se->h_load carried on
 * the root cfs_rq).  reweight_task_fair() is the single entry point that keeps
 * both halves consistent, so BORE drives that instead.
 */
extern void reweight_task_fair(struct rq *rq, struct task_struct *p,
			       const struct load_weight *lw);
#else
extern void reweight_entity(
	struct cfs_rq *cfs_rq, struct sched_entity *se, unsigned long weight);
#endif

#endif /* _KERNEL_SCHED_BORE_H */
