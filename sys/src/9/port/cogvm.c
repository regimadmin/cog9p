/*
 * Cognitive Virtual Machine (CogVM)
 * 
 * Kernel-level cognitive processor inspired by Inferno's Dis VM.
 * Executes cognitive operations as first-class kernel primitives.
 * 
 * The CogVM is a revolutionary approach where thinking and reasoning
 * are not layered on top of the OS, but ARE the OS itself.
 * 
 * Core concepts:
 *   - Cognitive Instructions: Kernel-level cognitive operations
 *   - Cognitive Processes: Processes that think and reason
 *   - Cognitive Scheduler: Schedules based on attention values
 *   - Cognitive Memory: AtomSpace-aware memory management
 */

#include	"u.h"
#include	"../port/lib.h"
#include	"mem.h"
#include	"dat.h"
#include	"fns.h"
#include	"../port/error.h"

/*
 * CogInstr, CogProgram, CogProc, and the COG* instruction opcodes are
 * defined canonically in portdat.h (included via dat.h).
 */

/* Global Cognitive VM State */
static struct {
	CogProc		**procs;	/* Cognitive processes */
	int		nprocs;		/* Number of processes */
	int		maxprocs;	/* Maximum processes */
	ulong		totalcycles;	/* Total cycles */
	ulong		totalinfer;	/* Total inferences */
	int		quantum;	/* Cognitive time quantum */
	Lock;
} cogvm;

/* Initialize Cognitive VM */
void
cogvminit(void)
{
	cogvm.maxprocs = 1024;
	cogvm.procs = malloc(cogvm.maxprocs * sizeof(CogProc*));
	if(cogvm.procs == nil)
		panic("cogvminit: no memory");
	cogvm.nprocs = 0;
	cogvm.totalcycles = 0;
	cogvm.totalinfer = 0;
	cogvm.quantum = 10;	/* 10 cognitive cycles per quantum */
}

/* Create cognitive process */
CogProc*
cogproccreate(Proc *p)
{
	CogProc *cp;

	lock(&cogvm);
	if(cogvm.nprocs >= cogvm.maxprocs) {
		unlock(&cogvm);
		return nil;
	}

	cp = malloc(sizeof(CogProc));
	if(cp == nil) {
		unlock(&cogvm);
		return nil;
	}

	cp->cogpid = cogvm.nprocs;
	cp->proc = p;
	cp->ext = p != nil ? p->cogext : nil;
	cp->program = nil;
	cp->nregs = 16;
	cp->regs = malloc(cp->nregs * sizeof(int));
	if(cp->regs == nil) {
		free(cp);
		unlock(&cogvm);
		return nil;
	}
	cp->sti = 100;		/* Initial STI */
	cp->lti = 50;		/* Initial LTI */
	cp->cycles = 0;
	cp->pc = 0;
	cp->code = nil;
	cp->codelen = 0;
	cp->stack = nil;
	cp->sp = 0;
	cp->stacksize = 0;
	cp->state = CogIdle;

	cogvm.procs[cogvm.nprocs++] = cp;
	unlock(&cogvm);

	return cp;
}

/* Free cognitive VM process */
void
cogprocfree(CogProc *cp)
{
	int i;

	if(cp == nil)
		return;

	lock(&cogvm);
	for(i = 0; i < cogvm.nprocs; i++) {
		if(cogvm.procs[i] == cp) {
			cogvm.procs[i] = cogvm.procs[--cogvm.nprocs];
			cogvm.procs[cogvm.nprocs] = nil;
			break;
		}
	}
	unlock(&cogvm);

	if(cp->proc != nil && cp->proc->cogproc == cp)
		cp->proc->cogproc = nil;
	free(cp->regs);
	free(cp);
}

/* Find cognitive VM process associated with a kernel Proc */
CogProc*
cogvmfindproc(Proc *p)
{
	int i;

	if(p != nil && p->cogproc != nil)
		return p->cogproc;

	lock(&cogvm);
	for(i = 0; i < cogvm.nprocs; i++) {
		if(cogvm.procs[i] != nil && cogvm.procs[i]->proc == p) {
			unlock(&cogvm);
			return cogvm.procs[i];
		}
	}
	unlock(&cogvm);
	return nil;
}

/* Execute one cognitive instruction */
static int
cogvmexec(CogProc *cp, CogInstr *instr)
{
	lock(cp);
	
	switch(instr->op) {
	case COGnop:
		/* No operation */
		break;

	case COGcreate:
		/* Create atom - integrates with devcog kernel AtomSpace */
		/* For full implementation, would call cogatomcreate from devcog.c */
		/* Placeholder increments cycle counter */
		break;

	case COGlink:
		/* Link atoms together */
		/* For full implementation, would create link in kernel AtomSpace */
		break;

	case COGquery:
		/* Query AtomSpace */
		/* For full implementation, would call cogatomfind from devcog.c */
		instr->arg1 = 0;  /* Return number of matching atoms */
		break;

	case COGinfer:
		/* Perform PLN inference */
		/* For full implementation, would call cogplndeduction from devcog.c */
		cogvm.totalinfer++;
		break;

	case COGfocus:
		/* Update attention focus */
		/* For full implementation, would update atom STI values */
		break;

	case COGspread:
		/* Spread activation through graph */
		/* For full implementation, would call cogecanupdate from devcog.c */
		break;

	case COGpattern:
		/* Pattern matching */
		/* For full implementation, would traverse kernel AtomSpace */
		break;

	case COGmine:
		/* Pattern mining */
		/* For full implementation, would discover patterns in AtomSpace */
		break;

	case COGreason:
		/* Symbolic reasoning */
		/* For full implementation, would chain multiple inference rules */
		cogvm.totalinfer++;
		break;

	case COGlearn:
		/* Learning operation */
		/* For full implementation, would update truth values and attention */
		break;

	case COGhalt:
		/* Halt cognitive VM execution */
		cp->state = CogIdle;
		break;

	default:
		unlock(cp);
		return -1;
	}

	cp->cycles++;
	cogvm.totalcycles++;
	unlock(cp);
	return 0;
}

/* Execute cognitive program for one quantum */
int
cogvmrun(CogProc *cp)
{
	CogProgram *prog;
	int i, n;

	if(cp == nil || cp->program == nil)
		return -1;

	prog = cp->program;
	lock(prog);
	
	n = cogvm.quantum;
	for(i = 0; i < n && prog->pc < prog->ninstr; i++) {
		if(cogvmexec(cp, &prog->instrs[prog->pc]) < 0) {
			unlock(prog);
			return -1;
		}
		prog->pc++;
	}
	
	unlock(prog);
	return prog->pc < prog->ninstr ? 0 : 1;	/* 0=continue, 1=done */
}

/* Cognitive Scheduler - Schedule based on attention values */
CogProc*
cogschedule(void)
{
	CogProc *best, *cp;
	int i, maxpri;

	lock(&cogvm);
	
	best = nil;
	maxpri = -1;
	
	/* Find process with highest STI (short-term importance) */
	for(i = 0; i < cogvm.nprocs; i++) {
		cp = cogvm.procs[i];
		if(cp->sti > maxpri) {
			maxpri = cp->sti;
			best = cp;
		}
	}
	
	unlock(&cogvm);
	return best;
}

/* Allocate cognitive attention to process */
void
cogallocate(CogProc *cp, short sti, short lti)
{
	lock(cp);
	cp->sti += sti;
	cp->lti += lti;
	unlock(cp);
}

/* Decay attention values for all cognitive processes */
void
cogdecay(float rate)
{
	int i;
	CogProc *cp;

	lock(&cogvm);
	for(i = 0; i < cogvm.nprocs; i++) {
		cp = cogvm.procs[i];
		lock(cp);
		cp->sti = (short)(cp->sti * rate);
		unlock(cp);
	}
	unlock(&cogvm);
}

/* Get cognitive VM statistics */
void
cogvmstats(ulong *cycles, ulong *inferences, int *nprocs)
{
	lock(&cogvm);
	*cycles = cogvm.totalcycles;
	*inferences = cogvm.totalinfer;
	*nprocs = cogvm.nprocs;
	unlock(&cogvm);
}

/* Cognitive fork - Create child cognitive process */
CogProc*
cogfork(CogProc *parent)
{
	CogProc *child;
	int i;

	child = cogproccreate(parent->proc);
	if(child == nil)
		return nil;

	/* Inherit cognitive state from parent */
	lock(parent);
	child->sti = parent->sti / 2;	/* Split attention */
	child->lti = parent->lti / 2;
	
	/* Copy registers */
	for(i = 0; i < parent->nregs && i < child->nregs; i++)
		child->regs[i] = parent->regs[i];
	
	unlock(parent);
	return child;
}

/* Cognitive merge - Merge two cognitive processes */
int
cogmerge(CogProc *cp1, CogProc *cp2)
{
	lock(cp1);
	lock(cp2);
	
	/* Merge attention values */
	cp1->sti += cp2->sti;
	cp1->lti += cp2->lti;
	cp1->cycles += cp2->cycles;
	
	unlock(cp2);
	unlock(cp1);
	
	return 0;
}

/* Integrate cognitive VM with kernel scheduler */
void
cogintegrate(Proc *p)
{
	CogProc *cp;

	if(p == nil)
		return;

	/* Create cognitive process for kernel process */
	cp = cogproccreate(p);
	if(cp == nil)
		return;

	/* Link back to kernel process */
	p->cogproc = cp;
}

/* Internal Cognitive VM think helper (invoked by syscogthink in syscog.c) */
int
cogvmthink(int op, int arg1, int arg2, void *data)
{
	CogInstr instr;
	CogProc *cp;

	cp = cogvmfindproc(up);
	if(cp == nil) {
		lock(&cogvm);
		cp = cogvm.nprocs > 0 ? cogvm.procs[0] : nil;
		unlock(&cogvm);
	}
	if(cp == nil)
		return -1;

	/* Execute cognitive operation */
	instr.op = op;
	instr.arg1 = arg1;
	instr.arg2 = arg2;
	instr.arg3 = 0;
	instr.data = data;

	return cogvmexec(cp, &instr);
}

/* Internal Cognitive VM wait helper (invoked by syscogwait in syscog.c) */
int
cogvmwait(void)
{
	CogProc *cp;

	cp = cogvmfindproc(up);
	if(cp == nil)
		return -1;

	/* Wait for cognitive operation to complete */
	/* This would integrate with rendezvous/sleep */
	return 0;
}

/* Internal Cognitive VM PLN inference helper (invoked by syscoginfer) */
int
cogvminfer(int rule, ulong *atoms, int natoms)
{
	CogAtom *results[MAXINFERATOMS];
	CogAtom **inputs;
	int i, nresults;

	if(atoms == nil || natoms <= 0 || natoms > MAXINFERATOMS)
		return -1;

	inputs = smalloc(natoms * sizeof(CogAtom*));
	if(inputs == nil)
		return -1;

	for(i = 0; i < natoms; i++){
		inputs[i] = cogfind(atoms[i]);
		if(inputs[i] == nil){
			free(inputs);
			return -1;
		}
	}

	nresults = cogplninfer(rule, inputs, natoms, results);
	free(inputs);
	return nresults;
}

/* Internal Cognitive VM focus helper (invoked by syscogfocus) */
int
cogvmfocus(ulong atomid)
{
	CogAtom *a;

	a = cogfind(atomid);
	if(a == nil)
		return -1;

	cogecanstimulate(a, FOCUSSTIAMOUNT);
	return 0;
}

/* Internal Cognitive VM spread helper (invoked by syscogspread) */
int
cogvmspread(ulong atomid, short amount)
{
	CogAtom *a;

	a = cogfind(atomid);
	if(a == nil)
		return -1;

	cogecanspread(a, amount);
	return 0;
}
