/*	SC	A Spreadsheet Calculator
 *		Expression interpreter and assorted support routines.
 *
 *		original by James Gosling, September 1982
 *		modified by Mark Weiser and Bruce Israel, 
 *			University of Maryland
 *
 *              More mods Robert Bond, 12/86
 *		More mods by Alan Silverstein, 3-4/88, see list of changes.
 *              dfs recalc by Norman Ramsey, 1/96
 *		$Revision: 1.1 $
 */

#include <sys/types.h>
#ifdef aiws
#undef _C_func			/* Fixes for undefined symbols on AIX */
#endif

#ifdef IEEE_MATH
#include <ieeefp.h>
#endif /* IEEE_MATH */

#include <math.h>
#include <signal.h>
#include <setjmp.h>
#include <stdio.h>
#include <ctype.h>

extern int errno;		/* set by math functions */
#ifdef BSD42
#include <strings.h>
#include <sys/time.h>
#ifndef strchr
#define strchr index
#endif
#else
#include <time.h>
#ifndef SYSIII
#include <string.h>
#endif
#endif

#include <assert.h>

#include <curses.h>
#include "sc.h"

#if defined(RE_COMP)
char *re_comp();
#endif
#if defined(REGCMP)
char *regcmp();
char *regex();
#endif

#define CLEAR(p, f) ((p)->flags &= ~(f))
#define SET(p, f)   ((p)->flags |=  (f))

/* recalc_vis --- started recalculating a cell
   recalc_done    finished recalculating a cell 
   recalc_new     finished, and the cell's value changed
*/


static FILE *logfile;

/* used to detect cycles */

typedef struct cell {
    struct ent *p;
    struct cell *parent;
} Cell;

static int dfs_visit(struct ent *p, Cell *parent);
int dfs_recalc(void);
static int recalculate_children(struct ent *);
static int evisit(struct enode *);
static int svisit(struct enode *);
static void open_log(void);
static void log_recalc(struct ent *);

int dfs_recalc () {
    int i,j;
    struct ent *p;
    int cycles;

    for (i=0; i<=maxrow; i++)
      for (j=0; j<=maxcol; j++)
	if ((p = *ATBL(tbl,i,j)) && !(p->flags&is_locked))
	  CLEAR(p, recalc_vis | recalc_done | recalc_new);

    open_log();
    /*fprintf(logfile, "Starting recalculation...\n");*/
    cycles = 0;
    for (i=0; i<=maxrow; i++)
      for (j=0; j<=maxcol; j++)
	if ((p = *ATBL(tbl,i,j)) && !(p->flags&is_locked))
	  if (p->expr)
	    cycles += dfs_visit(p, NULL);
	  else
	    SET(p, recalc_done | recalc_vis);
    /*fprintf(logfile, "Finished recalculation.\n");*/

    return cycles;
}
	   
static int dfs_visit(struct ent *p, Cell *parent) {
    Cell cur;
    int count, cycles;
    cur.p = p; cur.parent = parent;

    if ((p->flags & recalc_vis) && !(p->flags & recalc_done)) {
	error("Cell %s is part of a cyclic dependency", v_name(p->row, p->col));
	return 1;
    } else if (!(p->flags & recalc_done)) {
	SET(p, recalc_vis);
	cycles = 0;
	if (p->expr) {
	    cycles += recalculate_children(p);
	    RealEvalOne(p, p->row, p->col, &count);
	}
	log_recalc(p);
	SET(p, recalc_done);
	return cycles;
    } else {
	return 0;
    }
}

static int recalculate_children(struct ent *p) {
    if (p->flags & is_strexpr) {
	svisit(p->expr);
    } else {
	evisit(p->expr);
    }
}

static int evisit(struct enode *e) {
    if (!e)
      return 0;
    else 
      switch (e->op) {
	case '+':	
	case '-':
	case '*':
	case '/':
	case '%': 
	case '^':
	case '<':
	case '=':
	case '>':
	case '&':
	case '|':
	  return (evisit(e->e.o.left) + evisit(e->e.o.right));
	case IF:
	case '?':	
	  return evisit(e->e.o.left) + evisit(e->e.o.right->e.o.left) +
						evisit(e->e.o.right->e.o.right);
	case 'm':	
	case 'f':	
	case '~':	return evisit(e->e.o.right);
	case O_CONST:	return 0;
	case O_VAR:	return dfs_visit (e->e.v.vp, NULL);

	case INDEX:
	case LOOKUP:
	case HLOOKUP:
	case VLOOKUP:
	    {	register r,c;
		register maxr, maxc;
		register minr, minc;
		maxr = e->e.o.right->e.r.right.vp -> row;
		maxc = e->e.o.right->e.r.right.vp -> col;
		minr = e->e.o.right->e.r.left.vp -> row;
		minc = e->e.o.right->e.r.left.vp -> col;
		if (minr>maxr) r = maxr, maxr = minr, minr = r;
		if (minc>maxc) c = maxc, maxc = minc, minc = c;
		error("correct recalc not available for index and lookup");
		return 0;
	    }
	case REDUCE | '+':
 	case REDUCE | '*':
 	case REDUCE | 'a':
 	case REDUCE | 'c':
 	case REDUCE | 's':
	case REDUCE | MAX:
	case REDUCE | MIN:
	    {	register r,c;
		register maxr, maxc;
		register minr, minc;
		maxr = e->e.r.right.vp -> row;
		maxc = e->e.r.right.vp -> col;
		minr = e->e.r.left.vp -> row;
		minc = e->e.r.left.vp -> col;
		if (minr>maxr) r = maxr, maxr = minr, minr = r;
		if (minc>maxc) c = maxc, maxc = minc, minc = c;
		return visitrange(minr, minc, maxr, maxc);
	    }
	case ABS:	 
	case ACOS:	 
	case ASIN:	 
	case ATAN:	 return evisit(e->e.o.right);
	case ATAN2:	 return (evisit(e->e.o.left) + evisit(e->e.o.right));

	case CEIL:	 
	case COS:	 
	case EXP:	 
	case FABS:	 
	case FLOOR:	 return evisit(e->e.o.right);
	case HYPOT:	 return (evisit(e->e.o.left) + evisit(e->e.o.right));
	case LOG:	 
	case LOG10:	 return evisit(e->e.o.right);
	case POW:	 return (evisit(e->e.o.left) + evisit(e->e.o.right));
	case SIN:	 
	case SQRT:	 
	case TAN:	 
	case DTR:	 
	case RTD:	 
	case RND:       return evisit(e->e.o.right);
        case ROUND:     return evisit(e->e.o.right) + evisit(e->e.o.left);
	case FV:
	case PV:
	case PMT:	return evisit(e->e.o.left) + 
				   evisit(e->e.o.right->e.o.left) +
				      evisit(e->e.o.right->e.o.right);
	case HOUR:	
	case MINUTE:	
	case SECOND:	
	case MONTH:	
	case DAY:	
	case YEAR:	return evisit(e->e.o.right);
	case NOW:	return 0;
	case DTS:	
	case TTS:	return evisit(e->e.o.left) + 
	                         evisit(e->e.o.right->e.o.left) +
				 evisit(e->e.o.right->e.o.right);
	case STON:	return evisit(e->e.o.right);
	case EQS:       return svisit(e->e.o.right) + svisit(e->e.o.left);
	case LMAX:	
	case LMIN:	error("correct recalc not availble for list"); return 0;
	case NVAL:      return svisit(e->e.o.left) + evisit(e->e.o.right);
	case MYROW:	
	case MYCOL:	
	case NUMITER:	return 0;
	default:	error ("Illegal numeric expression");
      }
}

int visitrange(minr, minc, maxr, maxc)
     int minr, minc, maxr, maxc;
{
    int cycles = 0;
    struct ent *p;
    int r,c;

    for (r = minr; r<=maxr; r++)
	for (c = minc; c<=maxc; c++)
	    if ((p = *ATBL(tbl, r, c)) && p->flags&is_valid)
	      cycles += dfs_visit(p, NULL);
    return cycles;
}


static int svisit(struct enode *se) {
    if (se == (struct enode *)0) return 0;
    switch (se->op) {
	case O_SCONST: return 0;
	case O_VAR:    return dfs_visit(se->e.v.vp, NULL);
	case '#':    return (svisit(se->e.o.left) + svisit(se->e.o.right));
	case 'f':    return(svisit(se->e.o.right));
	case IF:
	case '?':    return(evisit(se->e.o.left) + svisit(se->e.o.right->e.o.left)
					     + svisit(se->e.o.right->e.o.right));
	case DATE:   return(evisit(se->e.o.right));
	case FMT:    return(svisit(se->e.o.left) + evisit(se->e.o.right));
	case UPPER:  
	case LOWER:  
	case CAPITAL:return svisit(se->e.o.right);
 	case STINDEX:
 		{	register r,c;
 		register maxr, maxc;
 		register minr, minc;
 		maxr = se->e.o.right->e.r.right.vp -> row;
 		maxc = se->e.o.right->e.r.right.vp -> col;
 		minr = se->e.o.right->e.r.left.vp -> row;
 		minc = se->e.o.right->e.r.left.vp -> col;
 		if (minr>maxr) r = maxr, maxr = minr, minr = r;
 		if (minc>maxc) c = maxc, maxc = minc, minc = c;
 	        error("correct recalc not availble for string index");
		return 0;
		}
	case EXT:    
	case SVAL:   return(svisit(se->e.o.left) + evisit(se->e.o.right));
	case SUBSTR: return(svisit(se->e.o.left) +
			    evisit(se->e.o.right->e.o.left) +
			    evisit(se->e.o.right->e.o.right));
	case COLTOA: return evisit(se->e.o.right);
	default:
		     error ("Illegal string expression");
	  return 0;
	}
}

static void open_log() {
    return;
    if (!logfile) logfile = fopen("recalc.log", "w");
    assert(logfile);
}

static void log_recalc(struct ent *p) {
    return;
    open_log();
    fprintf(logfile, "Recalculated %s = %g (%svalid)\n", v_name(p->row, p->col),
	    p->v, p->flags & is_valid ? "" : "in");
}
