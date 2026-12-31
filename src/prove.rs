//! Static range, overflow, and bounds-check prover over HIR.
//!
//! Computes sound integer intervals, symbolic upper bounds, and minimum list
//! lengths per function so `codegen` can omit provably safe runtime checks.

use crate::ast::{BinOp, UnOp};
use crate::diag::Span;
use crate::hir::{Arg, Expr, ExprKind, Func, IntTy, LocalId, Mode, Op, Program, Stmt, Ty};
use std::collections::{HashMap, HashSet};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Interval {
    pub lo: i128,
    pub hi: i128,
}

impl Interval {
    pub const EMPTY: Interval = Interval { lo: 1, hi: 0 };

    pub fn new(lo: i128, hi: i128) -> Self {
        Self { lo, hi }
    }

    pub fn exact(v: i128) -> Self {
        Self { lo: v, hi: v }
    }

    pub fn from_ty(ty: &Ty) -> Self {
        match ty {
            Ty::Int(it) => Self { lo: it.lowest(), hi: it.highest() },
            _ => Self::EMPTY,
        }
    }

    pub fn is_empty(self) -> bool {
        self.lo > self.hi
    }

    pub fn contains_ty(self, it: IntTy) -> bool {
        !self.is_empty() && self.lo >= it.lowest() && self.hi <= it.highest()
    }

    pub fn join(self, other: Self) -> Self {
        if self.is_empty() {
            return other;
        }
        if other.is_empty() {
            return self;
        }
        Self { lo: self.lo.min(other.lo), hi: self.hi.max(other.hi) }
    }

    pub fn intersect(self, other: Self) -> Self {
        if self.is_empty() || other.is_empty() {
            return Self::EMPTY;
        }
        Self { lo: self.lo.max(other.lo), hi: self.hi.min(other.hi) }
    }

    pub fn add(self, other: Self) -> Option<Self> {
        if self.is_empty() || other.is_empty() {
            return None;
        }
        Some(Self { lo: self.lo.checked_add(other.lo)?, hi: self.hi.checked_add(other.hi)? })
    }

    pub fn sub(self, other: Self) -> Option<Self> {
        if self.is_empty() || other.is_empty() {
            return None;
        }
        Some(Self { lo: self.lo.checked_sub(other.hi)?, hi: self.hi.checked_sub(other.lo)? })
    }

    pub fn mul(self, other: Self) -> Option<Self> {
        if self.is_empty() || other.is_empty() {
            return None;
        }
        let p = [
            self.lo.checked_mul(other.lo)?,
            self.lo.checked_mul(other.hi)?,
            self.hi.checked_mul(other.lo)?,
            self.hi.checked_mul(other.hi)?,
        ];
        Some(Self { lo: *p.iter().min().unwrap(), hi: *p.iter().max().unwrap() })
    }

    pub fn neg(self) -> Option<Self> {
        if self.is_empty() {
            return None;
        }
        Some(Self { lo: self.hi.checked_neg()?, hi: self.lo.checked_neg()? })
    }
}

/// Proven-safe check sites for a single function, keyed by HIR `Span`.
#[derive(Default)]
pub struct FuncProof {
    pub no_overflow: HashSet<Span>,
    pub no_div_check: HashSet<Span>,
    /// Divisions and multiplications where neither side can be negative.
    pub non_neg: HashSet<Span>,
    pub no_shift_check: HashSet<Span>,
    pub no_bounds_check: HashSet<Span>,
    /// Inclusive `ForRange` loops whose `hi` is strictly below `it.highest()`,
    /// so `v++` cannot overflow and C can emit `for (t v = lo; v <= hi; v++)`.
    pub safe_inclusive_for: HashSet<Span>,
}

/// Proven-safe check sites across the whole program, indexed by function id.
pub struct ProgramProof {
    pub funcs: Vec<FuncProof>,
}

#[derive(Clone)]
struct FuncSummary {
    param_ivs: Vec<Interval>,
    param_min_len: Vec<Option<i128>>,
    ret_iv: Interval,
    ret_min_len: Option<i128>,
}

impl FuncSummary {
    fn new(f: &Func) -> Self {
        Self {
            param_ivs: vec![Interval::EMPTY; f.params.len()],
            param_min_len: vec![None; f.params.len()],
            ret_iv: Interval::EMPTY,
            ret_min_len: None,
        }
    }

    fn full(f: &Func) -> Self {
        Self {
            param_ivs: f.params.iter().map(|&id| Interval::from_ty(&f.locals[id].ty)).collect(),
            param_min_len: vec![Some(0); f.params.len()],
            ret_iv: Interval::from_ty(&f.ret),
            ret_min_len: Some(0),
        }
    }
}

pub fn prove(prog: &Program) -> ProgramProof {
    let mut summaries: Vec<FuncSummary> = prog.funcs.iter().map(FuncSummary::new).collect();
    for round in 0..4 {
        let mut next: Vec<FuncSummary> = prog.funcs.iter().map(FuncSummary::new).collect();
        let mut proofs = Vec::with_capacity(prog.funcs.len());
        for (idx, f) in prog.funcs.iter().enumerate() {
            proofs.push(prove_func(idx, f, &summaries[idx], &summaries, &mut next));
        }
        if round == 3 {
            return ProgramProof { funcs: proofs };
        }
        let mut changed = false;
        for (idx, f) in prog.funcs.iter().enumerate() {
            let old = &summaries[idx];
            let nw = &mut next[idx];
            for p in 0..f.params.len() {
                if old.param_ivs[p] != nw.param_ivs[p] || old.param_min_len[p] != nw.param_min_len[p] {
                    changed = true;
                }
            }
            if old.ret_iv != nw.ret_iv || old.ret_min_len != nw.ret_min_len {
                changed = true;
            }
            if round == 2 && changed {
                *nw = FuncSummary::full(f);
            }
        }
        summaries = next;
        if !changed {
            // One final clean pass with stabilized summaries.
            let mut dummy: Vec<FuncSummary> = prog.funcs.iter().map(FuncSummary::new).collect();
            let proofs = prog
                .funcs
                .iter()
                .enumerate()
                .map(|(idx, f)| prove_func(idx, f, &summaries[idx], &summaries, &mut dummy))
                .collect();
            return ProgramProof { funcs: proofs };
        }
    }
    unreachable!()
}

#[derive(Clone)]
struct State {
    intervals: Vec<Interval>,
    list_min_len: Vec<i128>,
    lt_vars: HashSet<(LocalId, LocalId)>,
    le_vars: HashSet<(LocalId, LocalId)>,
    lt_len: HashSet<(LocalId, LocalId)>,
}

impl State {
    fn new(f: &Func) -> Self {
        let n = f.locals.len();
        let intervals = f.locals.iter().map(|l| Interval::from_ty(&l.ty)).collect();
        Self {
            intervals,
            list_min_len: vec![0; n],
            lt_vars: HashSet::new(),
            le_vars: HashSet::new(),
            lt_len: HashSet::new(),
        }
    }

    fn invalidate_local(&mut self, id: LocalId, ty: &Ty) {
        self.intervals[id] = Interval::from_ty(ty);
        self.lt_vars.retain(|&(a, b)| a != id && b != id);
        self.le_vars.retain(|&(a, b)| a != id && b != id);
        self.lt_len.retain(|&(a, b)| a != id && b != id);
        if matches!(ty, Ty::List(_)) {
            self.list_min_len[id] = 0;
        }
    }

    fn invalidate_list_len(&mut self, id: LocalId) {
        self.list_min_len[id] = 0;
        self.lt_len.retain(|&(_, b)| b != id);
    }

    fn join(&self, other: &Self, f: &Func) -> Self {
        let intervals = self
            .intervals
            .iter()
            .zip(&other.intervals)
            .zip(&f.locals)
            .map(|((&a, &b), l)| {
                if matches!(l.ty, Ty::Int(_)) { a.join(b) } else { Interval::EMPTY }
            })
            .collect();
        let list_min_len = self.list_min_len.iter().zip(&other.list_min_len).map(|(&a, &b)| a.min(b)).collect();
        let lt_vars = self.lt_vars.intersection(&other.lt_vars).copied().collect();
        let le_vars = self.le_vars.intersection(&other.le_vars).copied().collect();
        let lt_len = self.lt_len.intersection(&other.lt_len).copied().collect();
        Self { intervals, list_min_len, lt_vars, le_vars, lt_len }
    }
}

fn prove_func(
    my_idx: usize,
    f: &Func,
    my_sum: &FuncSummary,
    all_sums: &[FuncSummary],
    out_sums: &mut [FuncSummary],
) -> FuncProof {
    let mut ctx = Prover {
        f,
        my_idx,
        all_sums,
        out_sums,
        record_calls: true,
        proof: FuncProof::default(),
    };
    if f.is_extern {
        return ctx.proof;
    }
    let mut state = State::new(f);
    for (i, &pid) in f.params.iter().enumerate() {
        if !my_sum.param_ivs[i].is_empty() && matches!(f.locals[pid].ty, Ty::Int(_)) {
            state.intervals[pid] = my_sum.param_ivs[i];
        }
        if let Some(ml) = my_sum.param_min_len[i] {
            if matches!(f.locals[pid].ty, Ty::List(_)) {
                state.list_min_len[pid] = ml;
            }
        }
    }
    ctx.stmts(&f.body, &mut state);
    ctx.proof
}

struct Prover<'a> {
    f: &'a Func,
    my_idx: usize,
    all_sums: &'a [FuncSummary],
    out_sums: &'a mut [FuncSummary],
    record_calls: bool,
    proof: FuncProof,
}

/// Summary of how a loop body mutates locals.
struct LoopMods {
    all_mutated: HashSet<LocalId>,
    list_pushed: HashSet<LocalId>,
    list_other: HashSet<LocalId>,
    mono_inc: HashMap<LocalId, i128>,
}

fn collect_mods(stmts: &[Stmt], state_before: &State, f: &Func) -> LoopMods {
    let mut all = HashSet::new();
    let mut pushed = HashSet::new();
    let mut list_other = HashSet::new();
    let mut inc_counts: HashMap<LocalId, usize> = HashMap::new();
    let mut other_int_mod: HashSet<LocalId> = HashSet::new();
    let mut mono_inc: HashMap<LocalId, i128> = HashMap::new();

    fn walk_expr(
        e: &Expr,
        all: &mut HashSet<LocalId>,
        pushed: &mut HashSet<LocalId>,
        list_other: &mut HashSet<LocalId>,
        other_int_mod: &mut HashSet<LocalId>,
    ) {
        match &e.kind {
            ExprKind::Field(b, _) | ExprKind::Try(b) => walk_expr(b, all, pushed, list_other, other_int_mod),
            ExprKind::Index(b, i) => {
                walk_expr(b, all, pushed, list_other, other_int_mod);
                walk_expr(i, all, pushed, list_other, other_int_mod);
            }
            ExprKind::If(c, a, b) => {
                for e in [c, a, b] { walk_expr(e, all, pushed, list_other, other_int_mod); }
            }
            ExprKind::Logic(_, a, b) => {
                walk_expr(a, all, pushed, list_other, other_int_mod);
                walk_expr(b, all, pushed, list_other, other_int_mod);
            }
            ExprKind::Op(op, args) => {
                for (idx, a) in args.iter().enumerate() {
                    walk_expr(&a.expr, all, pushed, list_other, other_int_mod);
                    if a.mode == Mode::Mut {
                        if let Some(root) = root_local(&a.expr) {
                            all.insert(root);
                            if matches!(op, Op::Push) && idx == 0 && matches!(a.expr.kind, ExprKind::Local(_)) {
                                pushed.insert(root);
                            } else {
                                list_other.insert(root);
                                other_int_mod.insert(root);
                            }
                        }
                    }
                }
            }
            _ => {}
        }
    }

    fn walk_stmts(
        stmts: &[Stmt],
        all: &mut HashSet<LocalId>,
        pushed: &mut HashSet<LocalId>,
        list_other: &mut HashSet<LocalId>,
        inc_counts: &mut HashMap<LocalId, usize>,
        other_int_mod: &mut HashSet<LocalId>,
    ) {
        for s in stmts {
            match s {
                Stmt::Let(id, e) => {
                    all.insert(*id);
                    other_int_mod.insert(*id);
                    list_other.insert(*id);
                    walk_expr(e, all, pushed, list_other, other_int_mod);
                }
                Stmt::Assign { target, value } => {
                    walk_expr(value, all, pushed, list_other, other_int_mod);
                    walk_expr(target, all, pushed, list_other, other_int_mod);
                    if let Some(root) = root_local(target) {
                        if matches!(target.kind, ExprKind::Local(_)) {
                            all.insert(root);
                            other_int_mod.insert(root);
                            list_other.insert(root);
                        }
                    }
                }
                Stmt::Update { target, op, value, .. } => {
                    walk_expr(&value.expr, all, pushed, list_other, other_int_mod);
                    walk_expr(target, all, pushed, list_other, other_int_mod);
                    if let Some(root) = root_local(target) {
                        all.insert(root);
                        if matches!(target.kind, ExprKind::Local(_)) && *op == BinOp::Add {
                            *inc_counts.entry(root).or_insert(0) += 1;
                        } else {
                            other_int_mod.insert(root);
                        }
                    }
                }
                Stmt::Expr(e) | Stmt::Return(Some(e)) => {
                    walk_expr(e, all, pushed, list_other, other_int_mod);
                }
                Stmt::If { cond, then, els } => {
                    walk_expr(cond, all, pushed, list_other, other_int_mod);
                    walk_stmts(then, all, pushed, list_other, inc_counts, other_int_mod);
                    walk_stmts(els, all, pushed, list_other, inc_counts, other_int_mod);
                }
                Stmt::While { cond, body } => {
                    walk_expr(cond, all, pushed, list_other, other_int_mod);
                    walk_stmts(body, all, pushed, list_other, inc_counts, other_int_mod);
                }
                Stmt::Unsafe(body) => {
                    walk_stmts(body, all, pushed, list_other, inc_counts, other_int_mod);
                }
                Stmt::ForRange { var, lo, hi, body, .. } => {
                    all.insert(*var);
                    other_int_mod.insert(*var);
                    walk_expr(lo, all, pushed, list_other, other_int_mod);
                    walk_expr(hi, all, pushed, list_other, other_int_mod);
                    walk_stmts(body, all, pushed, list_other, inc_counts, other_int_mod);
                }
                Stmt::ForEach { var, list, body } => {
                    all.insert(*var);
                    other_int_mod.insert(*var);
                    walk_expr(list, all, pushed, list_other, other_int_mod);
                    walk_stmts(body, all, pushed, list_other, inc_counts, other_int_mod);
                }
                Stmt::Match { subject, arms, els, .. } => {
                    walk_expr(subject, all, pushed, list_other, other_int_mod);
                    for a in arms {
                        for &(_, id) in &a.binds {
                            all.insert(id);
                            other_int_mod.insert(id);
                        }
                        walk_stmts(&a.body, all, pushed, list_other, inc_counts, other_int_mod);
                    }
                    if let Some(e) = els {
                        walk_stmts(e, all, pushed, list_other, inc_counts, other_int_mod);
                    }
                }
                Stmt::Return(None) | Stmt::Break | Stmt::Continue => {}
            }
        }
    }

    walk_stmts(stmts, &mut all, &mut pushed, &mut list_other, &mut inc_counts, &mut other_int_mod);

    // Identify variables incremented by a constant >= 0 (only in top-level/loop body).
    for (&id, &cnt) in &inc_counts {
        if cnt == 1 && !other_int_mod.contains(&id) {
            if let Some(step) = find_single_add_step(stmts, id, state_before, f) {
                if step >= 0 {
                    mono_inc.insert(id, step);
                }
            }
        }
    }

    LoopMods { all_mutated: all, list_pushed: pushed, list_other, mono_inc }
}

fn find_single_add_step(stmts: &[Stmt], target_id: LocalId, state: &State, f: &Func) -> Option<i128> {
    for s in stmts {
        match s {
            Stmt::Update { target, op: BinOp::Add, value, .. } => {
                if matches!(target.kind, ExprKind::Local(id) if id == target_id) {
                    let iv = eval_interval_readonly(&value.expr, state, f);
                    if !iv.is_empty() && iv.lo >= 0 && iv.hi == iv.lo {
                        return Some(iv.lo);
                    }
                    if !iv.is_empty() && iv.lo >= 0 {
                        return Some(iv.hi);
                    }
                }
            }
            Stmt::If { then, els, .. } => {
                if let Some(v) = find_single_add_step(then, target_id, state, f) {
                    return Some(v);
                }
                if let Some(v) = find_single_add_step(els, target_id, state, f) {
                    return Some(v);
                }
            }
            _ => {}
        }
    }
    None
}

fn s_span(_inclusive: bool, lo: &Expr, hi: &Expr) -> Span {
    lo.span.to(hi.span)
}

fn root_local(e: &Expr) -> Option<LocalId> {
    match &e.kind {
        ExprKind::Local(id) => Some(*id),
        ExprKind::Field(b, _) | ExprKind::Index(b, _) => root_local(b),
        _ => None,
    }
}

fn eval_interval_readonly(e: &Expr, state: &State, f: &Func) -> Interval {
    match &e.kind {
        ExprKind::Int(n) => Interval::exact(*n),
        ExprKind::Local(id) => state.intervals[*id],
        ExprKind::Op(Op::Binary(op), args) if args.len() == 2 => {
            let a = eval_interval_readonly(&args[0].expr, state, f);
            let b = eval_interval_readonly(&args[1].expr, state, f);
            match op {
                BinOp::Add | BinOp::AddWrap => a.add(b).unwrap_or_else(|| Interval::from_ty(&e.ty)),
                BinOp::Sub | BinOp::SubWrap => a.sub(b).unwrap_or_else(|| Interval::from_ty(&e.ty)),
                BinOp::Mul | BinOp::MulWrap => a.mul(b).unwrap_or_else(|| Interval::from_ty(&e.ty)),
                _ => Interval::from_ty(&e.ty),
            }
        }
        ExprKind::Op(Op::Unary(UnOp::Neg), args) => {
            eval_interval_readonly(&args[0].expr, state, f).neg().unwrap_or_else(|| Interval::from_ty(&e.ty))
        }
        ExprKind::Op(Op::Len, args) if matches!(args[0].expr.kind, ExprKind::Local(_)) => {
            if let ExprKind::Local(id) = args[0].expr.kind {
                if matches!(args[0].expr.ty, Ty::List(_)) {
                    return Interval::new(state.list_min_len[id], i64::MAX as i128);
                }
            }
            Interval::new(0, i64::MAX as i128)
        }
        _ => Interval::from_ty(&e.ty),
    }
}

impl<'a> Prover<'a> {
    fn stmts(&mut self, stmts: &[Stmt], state: &mut State) -> bool {
        for s in stmts {
            if !self.stmt(s, state) {
                return false;
            }
        }
        true
    }

    /// Returns `false` if control flow definitely exits (return/break/continue).
    fn stmt(&mut self, s: &Stmt, state: &mut State) -> bool {
        match s {
            Stmt::Let(id, e) => {
                let iv = self.expr(e, state);
                state.invalidate_local(*id, &self.f.locals[*id].ty);
                if matches!(self.f.locals[*id].ty, Ty::Int(_)) {
                    state.intervals[*id] = iv.intersect(Interval::from_ty(&self.f.locals[*id].ty));
                } else if matches!(self.f.locals[*id].ty, Ty::List(_)) {
                    state.list_min_len[*id] = self.expr_min_len(e, state);
                }
            }
            Stmt::Assign { target, value } => {
                let iv = self.expr(value, state);
                if let ExprKind::Local(id) = target.kind {
                    let ty = self.f.locals[id].ty.clone();
                    state.invalidate_local(id, &ty);
                    if matches!(ty, Ty::Int(_)) {
                        state.intervals[id] = iv.intersect(Interval::from_ty(&ty));
                    } else if matches!(ty, Ty::List(_)) {
                        state.list_min_len[id] = self.expr_min_len(value, state);
                    }
                } else {
                    self.place_check(target, state);
                    if let Some(root) = root_local(target) {
                        if matches!(self.f.locals[root].ty, Ty::Int(_)) {
                            state.invalidate_local(root, &self.f.locals[root].ty.clone());
                        }
                    }
                }
            }
            Stmt::Update { target, op, value, span } => {
                let rhs = self.expr(&value.expr, state);
                if let ExprKind::Local(id) = target.kind {
                    let lhs = state.intervals[id];
                    let ty = &self.f.locals[id].ty;
                    if let Ty::Int(it) = ty {
                        self.check_binary_safety(*op, *it, lhs, rhs, *span);
                        let res = self.eval_binary(*op, lhs, rhs, ty);
                        state.invalidate_local(id, ty);
                        state.intervals[id] = res.intersect(Interval::from_ty(ty));
                    }
                } else {
                    let lhs = self.place_check(target, state);
                    if let Ty::Int(it) = &target.ty {
                        self.check_binary_safety(*op, *it, lhs, rhs, *span);
                    }
                }
            }
            Stmt::Expr(e) => {
                self.expr(e, state);
            }
            Stmt::If { cond, then, els } => {
                self.expr(cond, state);
                let mut then_s = state.clone();
                let mut els_s = state.clone();
                self.refine_cond(cond, true, &mut then_s);
                self.refine_cond(cond, false, &mut els_s);
                let t_live = self.stmts(then, &mut then_s);
                let e_live = self.stmts(els, &mut els_s);
                *state = match (t_live, e_live) {
                    (true, true) => then_s.join(&els_s, self.f),
                    (true, false) => then_s,
                    (false, true) => els_s,
                    (false, false) => return false,
                };
            }
            Stmt::Unsafe(body) => {
                if !self.stmts(body, state) {
                    return false;
                }
            }
            Stmt::While { cond, body } => {
                let mods = collect_mods(body, state, self.f);
                let pre = state.clone();
                let mut cand_lo: Vec<(LocalId, i128, Ty)> = vec![];
                // Widen modified locals for the loop invariant state.
                for &id in &mods.all_mutated {
                    let ty = self.f.locals[id].ty.clone();
                    if matches!(ty, Ty::List(_)) {
                        if !mods.list_other.contains(&id) && mods.list_pushed.contains(&id) {
                            // Push-only list: length only grows.
                            state.lt_len.retain(|&(a, _)| a != id);
                        } else {
                            state.invalidate_list_len(id);
                        }
                    } else if let Some(&step) = mods.mono_inc.get(&id) {
                        // Monotonic += step (>= 0): lower bound is preserved, upper bound widened.
                        let lo = pre.intervals[id].lo;
                        state.invalidate_local(id, &ty);
                        if let Ty::Int(it) = ty {
                            state.intervals[id] = Interval::new(lo.max(it.lowest()), it.highest());
                        }
                        let _ = step;
                    } else {
                        let lo = pre.intervals[id].lo;
                        state.invalidate_local(id, &ty);
                        if let Ty::Int(it) = ty {
                            if !pre.intervals[id].is_empty() && lo >= 0 {
                                cand_lo.push((id, lo, ty));
                                state.intervals[id] = Interval::new(lo, it.highest());
                            }
                        }
                    }
                }
                if !cand_lo.is_empty() {
                    let mut dummy_out = self.out_sums.to_vec();
                    let mut probe = Prover {
                        f: self.f,
                        my_idx: self.my_idx,
                        all_sums: self.all_sums,
                        out_sums: &mut dummy_out,
                        record_calls: false,
                        proof: FuncProof::default(),
                    };
                    let mut probe_s = state.clone();
                    probe.refine_cond(cond, true, &mut probe_s);
                    let live = probe.stmts(body, &mut probe_s);
                    let mut changed = false;
                    for (id, lo, ty) in cand_lo {
                        if live && (probe_s.intervals[id].is_empty() || probe_s.intervals[id].lo < lo) {
                            state.invalidate_local(id, &ty);
                            changed = true;
                        }
                    }
                    if changed {
                        let _ = ();
                    }
                }
                self.expr(cond, state);
                let mut body_s = state.clone();
                self.refine_cond(cond, true, &mut body_s);
                self.stmts(body, &mut body_s);
                // After loop: cond is false.
                self.refine_cond(cond, false, state);
            }
            Stmt::ForRange { var, lo, hi, inclusive, body } => {
                let lo_iv = self.expr(lo, state);
                let hi_iv = self.expr(hi, state);
                let mods = collect_mods(body, state, self.f);
                let var_ty = self.f.locals[*var].ty.clone();
                if *inclusive {
                    if let Ty::Int(it) = var_ty {
                        if !hi_iv.is_empty() && hi_iv.hi < it.highest() {
                            self.proof.safe_inclusive_for.insert(s_span(*inclusive, lo, hi));
                        }
                    }
                }

                // Compute max possible trip count for monotonic counters.
                let max_trips = if !lo_iv.is_empty() && !hi_iv.is_empty() {
                    hi_iv.hi.checked_sub(lo_iv.lo).and_then(|d| {
                        let d = if *inclusive { d.checked_add(1)? } else { d };
                        Some(d.max(0))
                    })
                } else {
                    None
                };

                let pre = state.clone();
                for &id in &mods.all_mutated {
                    if id == *var {
                        continue;
                    }
                    let ty = self.f.locals[id].ty.clone();
                    if matches!(ty, Ty::List(_)) {
                        if !mods.list_other.contains(&id) && mods.list_pushed.contains(&id) {
                            state.lt_len.retain(|&(a, _)| a != id);
                        } else {
                            state.invalidate_list_len(id);
                        }
                    } else if let (Some(&step), Some(trips)) = (mods.mono_inc.get(&id), max_trips) {
                        let old = pre.intervals[id];
                        state.invalidate_local(id, &ty);
                        if let (Some(add_max), Ty::Int(it)) = (step.checked_mul(trips), ty) {
                            let hi = old.hi.saturating_add(add_max).min(it.highest());
                            state.intervals[id] = Interval::new(old.lo.max(it.lowest()), hi);
                        }
                    } else {
                        state.invalidate_local(id, &ty);
                    }
                }

                let mut body_s = state.clone();
                let var_hi = if *inclusive { hi_iv.hi } else { hi_iv.hi.saturating_sub(1) };
                body_s.invalidate_local(*var, &var_ty);
                body_s.intervals[*var] = Interval::new(lo_iv.lo, var_hi).intersect(Interval::from_ty(&var_ty));
                if let ExprKind::Local(hi_id) = hi.kind {
                    if *inclusive {
                        body_s.le_vars.insert((*var, hi_id));
                    } else {
                        body_s.lt_vars.insert((*var, hi_id));
                    }
                }
                if !*inclusive {
                    if let ExprKind::Op(Op::Len, args) = &hi.kind {
                        if let ExprKind::Local(list_id) = args[0].expr.kind {
                            if matches!(args[0].expr.ty, Ty::List(_)) {
                                body_s.lt_len.insert((*var, list_id));
                            }
                        }
                    }
                }
                self.stmts(body, &mut body_s);

                // If a list is unconditionally pushed in a pure-trip-count loop, record its min length.
                let min_trips = if !lo_iv.is_empty() && !hi_iv.is_empty() {
                    hi_iv.lo.checked_sub(lo_iv.hi).and_then(|d| {
                        let d = if *inclusive { d.checked_add(1)? } else { d };
                        Some(d.max(0))
                    })
                } else {
                    None
                };
                if let Some(min_t) = min_trips {
                    for &list_id in &mods.list_pushed {
                        if !mods.list_other.contains(&list_id) {
                            let per_iter = count_unconditional_pushes(body, list_id, &body_s, self.f);
                            if per_iter > 0 {
                                state.list_min_len[list_id] =
                                    state.list_min_len[list_id].saturating_add(min_t.saturating_mul(per_iter));
                            }
                        }
                    }
                }
            }
            Stmt::ForEach { var, list, body } => {
                self.expr(list, state);
                let mods = collect_mods(body, state, self.f);
                for &id in &mods.all_mutated {
                    let ty = self.f.locals[id].ty.clone();
                    if matches!(ty, Ty::List(_)) && !mods.list_other.contains(&id) && mods.list_pushed.contains(&id) {
                        state.lt_len.retain(|&(a, _)| a != id);
                    } else {
                        state.invalidate_local(id, &ty);
                    }
                }
                let mut body_s = state.clone();
                body_s.invalidate_local(*var, &self.f.locals[*var].ty);
                self.stmts(body, &mut body_s);
            }
            Stmt::Match { subject, own, arms, els } => {
                self.expr(subject, state);
                if *own {
                    if let ExprKind::Local(id) = subject.kind {
                        state.invalidate_local(id, &self.f.locals[id].ty);
                    }
                }
                let mut joined: Option<State> = None;
                for arm in arms {
                    let mut arm_s = state.clone();
                    for &(_, id) in &arm.binds {
                        arm_s.invalidate_local(id, &self.f.locals[id].ty);
                    }
                    if self.stmts(&arm.body, &mut arm_s) {
                        joined = Some(match joined {
                            Some(j) => j.join(&arm_s, self.f),
                            None => arm_s,
                        });
                    }
                }
                if let Some(els_body) = els {
                    let mut els_s = state.clone();
                    if self.stmts(els_body, &mut els_s) {
                        joined = Some(match joined {
                            Some(j) => j.join(&els_s, self.f),
                            None => els_s,
                        });
                    }
                }
                match joined {
                    Some(j) => *state = j,
                    None => return false,
                }
            }
            Stmt::Return(e) => {
                if let Some(e) = e {
                    let iv = self.expr(e, state);
                    if self.record_calls {
                        if matches!(e.ty, Ty::Int(_)) {
                            let sum = &mut self.out_sums[self.my_idx];
                            sum.ret_iv = sum.ret_iv.join(iv);
                        } else if matches!(e.ty, Ty::List(_)) {
                            let ml = self.expr_min_len(e, state);
                            let sum = &mut self.out_sums[self.my_idx];
                            sum.ret_min_len = Some(sum.ret_min_len.map_or(ml, |old| old.min(ml)));
                        }
                    }
                }
                return false;
            }
            Stmt::Break | Stmt::Continue => return false,
        }
        true
    }

    fn expr_min_len(&self, e: &Expr, state: &State) -> i128 {
        match &e.kind {
            ExprKind::Op(Op::List, args) => args.len() as i128,
            ExprKind::Op(Op::Call(callee), _) => self.all_sums[*callee].ret_min_len.unwrap_or(0),
            ExprKind::Local(id) if matches!(e.ty, Ty::List(_)) => state.list_min_len[*id],
            _ => 0,
        }
    }

    fn place_check(&mut self, e: &Expr, state: &mut State) -> Interval {
        match &e.kind {
            ExprKind::Local(id) => state.intervals[*id],
            ExprKind::Field(b, _) => {
                self.place_check(b, state);
                Interval::from_ty(&e.ty)
            }
            ExprKind::Index(b, idx) => {
                let idx_iv = self.expr(idx, state);
                self.place_check(b, state);
                if self.prove_index_in_bounds(b, idx, idx_iv, state) {
                    self.proof.no_bounds_check.insert(e.span);
                }
                Interval::from_ty(&e.ty)
            }
            _ => Interval::from_ty(&e.ty),
        }
    }

    fn expr(&mut self, e: &Expr, state: &mut State) -> Interval {
        match &e.kind {
            ExprKind::Int(n) => Interval::exact(*n),
            ExprKind::Bool(_) | ExprKind::Float(_) | ExprKind::Str(_) => Interval::EMPTY,
            ExprKind::Local(id) => state.intervals[*id],
            ExprKind::Field(b, _) => {
                self.expr(b, state);
                Interval::from_ty(&e.ty)
            }
            ExprKind::Index(b, idx) => {
                self.expr(b, state);
                let idx_iv = self.expr(idx, state);
                if self.prove_index_in_bounds(b, idx, idx_iv, state) {
                    self.proof.no_bounds_check.insert(e.span);
                }
                Interval::from_ty(&e.ty)
            }
            ExprKind::Logic(_, a, b) => {
                self.expr(a, state);
                let mut rhs_s = state.clone();
                self.expr(b, &mut rhs_s);
                *state = state.join(&rhs_s, self.f);
                Interval::EMPTY
            }
            ExprKind::If(c, a, b) => {
                self.expr(c, state);
                let (mut then_s, mut els_s) = (state.clone(), state.clone());
                self.refine_cond(c, true, &mut then_s);
                self.refine_cond(c, false, &mut els_s);
                let iv = self.expr(a, &mut then_s).join(self.expr(b, &mut els_s));
                *state = then_s.join(&els_s, self.f);
                if iv.is_empty() { Interval::from_ty(&e.ty) } else { iv }
            }
            ExprKind::Try(inner) => {
                self.expr(inner, state);
                Interval::from_ty(&e.ty)
            }
            ExprKind::Op(op, args) => self.op(op, args, e, state),
        }
    }

    fn op(&mut self, op: &Op, args: &[Arg], e: &Expr, state: &mut State) -> Interval {
        let mut arg_ivs = Vec::with_capacity(args.len());
        for a in args {
            arg_ivs.push(self.expr(&a.expr, state));
        }
        // Apply mutations from Mode::Mut arguments.
        for (i, a) in args.iter().enumerate() {
            if a.mode == Mode::Mut {
                if let Some(root) = root_local(&a.expr) {
                    if matches!(op, Op::Push) && i == 0 && matches!(a.expr.kind, ExprKind::Local(_)) {
                        state.list_min_len[root] = state.list_min_len[root].saturating_add(1);
                    } else if matches!(op, Op::Pop | Op::Remove) && i == 0 && matches!(a.expr.kind, ExprKind::Local(_)) {
                        state.list_min_len[root] = (state.list_min_len[root] - 1).max(0);
                        state.lt_len.retain(|&(_, b)| b != root);
                    } else {
                        state.invalidate_local(root, &self.f.locals[root].ty.clone());
                    }
                }
            }
        }

        match op {
            Op::Binary(bop) if args.len() == 2 => {
                if let Ty::Int(it) = &args[0].expr.ty {
                    self.check_binary_safety(*bop, *it, arg_ivs[0], arg_ivs[1], e.span);
                    return self.eval_binary(*bop, arg_ivs[0], arg_ivs[1], &e.ty).intersect(Interval::from_ty(&e.ty));
                }
                Interval::from_ty(&e.ty)
            }
            Op::Unary(UnOp::Neg) if args.len() == 1 => {
                if let Ty::Int(it) = &e.ty {
                    if let Some(neg) = arg_ivs[0].neg() {
                        if neg.contains_ty(*it) {
                            self.proof.no_overflow.insert(e.span);
                        }
                        return neg.intersect(Interval::from_ty(&e.ty));
                    }
                }
                Interval::from_ty(&e.ty)
            }
            Op::Convert if args.len() == 1 => {
                if let (Ty::Int(_), Ty::Int(to_it)) = (&args[0].expr.ty, &e.ty) {
                    if arg_ivs[0].contains_ty(*to_it) {
                        self.proof.no_overflow.insert(e.span);
                    }
                    return arg_ivs[0].intersect(Interval::from_ty(&e.ty));
                }
                Interval::from_ty(&e.ty)
            }
            Op::Len if args.len() == 1 => {
                if let ExprKind::Local(id) = args[0].expr.kind {
                    if matches!(args[0].expr.ty, Ty::List(_)) {
                        return Interval::new(state.list_min_len[id], i64::MAX as i128);
                    }
                }
                Interval::new(0, i64::MAX as i128)
            }
            Op::Call(callee) | Op::Spawn(callee) => {
                if self.record_calls {
                    for (i, a) in args.iter().enumerate() {
                        if matches!(a.expr.ty, Ty::Int(_)) {
                            let sum = &mut self.out_sums[*callee];
                            sum.param_ivs[i] = sum.param_ivs[i].join(arg_ivs[i]);
                        } else if matches!(a.expr.ty, Ty::List(_)) {
                            let ml = self.expr_min_len(&a.expr, state);
                            let sum = &mut self.out_sums[*callee];
                            sum.param_min_len[i] = Some(sum.param_min_len[i].map_or(ml, |old| old.min(ml)));
                        }
                    }
                }
                if matches!(op, Op::Call(_)) && !self.all_sums[*callee].ret_iv.is_empty() && matches!(e.ty, Ty::Int(_)) {
                    self.all_sums[*callee].ret_iv
                } else {
                    Interval::from_ty(&e.ty)
                }
            }
            _ => Interval::from_ty(&e.ty),
        }
    }

    fn check_binary_safety(&mut self, op: BinOp, it: IntTy, a: Interval, b: Interval, span: Span) {
        match op {
            BinOp::Add => {
                if let Some(res) = a.add(b) {
                    if res.contains_ty(it) {
                        self.proof.no_overflow.insert(span);
                    }
                }
            }
            BinOp::Sub => {
                if let Some(res) = a.sub(b) {
                    if res.contains_ty(it) {
                        self.proof.no_overflow.insert(span);
                    }
                }
            }
            BinOp::Mul => {
                if !a.is_empty() && !b.is_empty() && a.lo >= 0 && b.lo >= 0 {
                    self.proof.non_neg.insert(span);
                }
                if let Some(res) = a.mul(b) {
                    if res.contains_ty(it) {
                        self.proof.no_overflow.insert(span);
                    }
                }
            }
            BinOp::Div | BinOp::Rem => {
                let non_zero = !b.is_empty() && (b.lo > 0 || b.hi < 0);
                if non_zero {
                    if !it.signed || b.lo > -1 || b.hi < -1 || (!a.is_empty() && a.lo > it.lowest()) {
                        self.proof.no_div_check.insert(span);
                    }
                    if !a.is_empty() && a.lo >= 0 && b.lo > 0 {
                        self.proof.non_neg.insert(span);
                    }
                }
            }
            BinOp::Shl | BinOp::Shr => {
                if !b.is_empty() && b.lo >= 0 && b.hi < it.bits as i128 {
                    self.proof.no_shift_check.insert(span);
                }
            }
            _ => {}
        }
    }

    fn eval_binary(&self, op: BinOp, a: Interval, b: Interval, ty: &Ty) -> Interval {
        match op {
            BinOp::Add => a.add(b).unwrap_or_else(|| Interval::from_ty(ty)),
            BinOp::Sub => a.sub(b).unwrap_or_else(|| Interval::from_ty(ty)),
            BinOp::Mul => a.mul(b).unwrap_or_else(|| Interval::from_ty(ty)),
            BinOp::Div if !b.is_empty() && b.lo > 0 && !a.is_empty() => {
                Interval::new(a.lo / b.hi.max(1), a.hi / b.lo.max(1))
            }
            BinOp::Rem if !b.is_empty() && b.lo > 0 && !a.is_empty() && a.lo >= 0 => {
                Interval::new(0, (b.hi - 1).min(a.hi))
            }
            _ => Interval::from_ty(ty),
        }
    }

    fn prove_index_in_bounds(&self, base: &Expr, idx: &Expr, idx_iv: Interval, state: &State) -> bool {
        if let Ty::Array(_, n) = base.ty {
            return !idx_iv.is_empty() && idx_iv.lo >= 0 && idx_iv.hi < n as i128;
        }
        let ExprKind::Local(list_id) = base.kind else {
            return false;
        };
        if !matches!(base.ty, Ty::List(_)) {
            return false;
        }
        // 1. Static interval vs known minimum list length.
        if !idx_iv.is_empty() && idx_iv.lo >= 0 && idx_iv.hi < state.list_min_len[list_id] {
            return true;
        }
        // 2. Symbolic `idx < list.len` with `idx >= 0`.
        if let ExprKind::Local(idx_id) = idx.kind {
            if !idx_iv.is_empty() && idx_iv.lo >= 0 && state.lt_len.contains(&(idx_id, list_id)) {
                return true;
            }
        }
        false
    }

    fn refine_cond(&self, cond: &Expr, truth: bool, state: &mut State) {
        if let ExprKind::Logic(is_and, a, b) = &cond.kind {
            if (*is_and && truth) || (!*is_and && !truth) {
                self.refine_cond(a, truth, state);
                self.refine_cond(b, truth, state);
            }
            return;
        }
        if let ExprKind::Op(Op::Unary(UnOp::Not), args) = &cond.kind {
            self.refine_cond(&args[0].expr, !truth, state);
            return;
        }
        let ExprKind::Op(Op::Binary(op), args) = &cond.kind else {
            return;
        };
        if args.len() != 2 || !matches!(args[0].expr.ty, Ty::Int(_)) {
            return;
        }
        let eff_op = if truth {
            *op
        } else {
            match op {
                BinOp::Lt => BinOp::Ge,
                BinOp::Le => BinOp::Gt,
                BinOp::Gt => BinOp::Le,
                BinOp::Ge => BinOp::Lt,
                BinOp::Eq => BinOp::Ne,
                BinOp::Ne => BinOp::Eq,
                _ => return,
            }
        };
        let (lhs, rhs) = (&args[0].expr, &args[1].expr);
        let l_iv = eval_interval_readonly(lhs, state, self.f);
        let r_iv = eval_interval_readonly(rhs, state, self.f);

        if let ExprKind::Local(lid) = lhs.kind {
            let cur = state.intervals[lid];
            let refined = match eff_op {
                BinOp::Lt if !r_iv.is_empty() => cur.intersect(Interval::new(i128::MIN, r_iv.hi.saturating_sub(1))),
                BinOp::Le if !r_iv.is_empty() => cur.intersect(Interval::new(i128::MIN, r_iv.hi)),
                BinOp::Gt if !r_iv.is_empty() => cur.intersect(Interval::new(r_iv.lo.saturating_add(1), i128::MAX)),
                BinOp::Ge if !r_iv.is_empty() => cur.intersect(Interval::new(r_iv.lo, i128::MAX)),
                BinOp::Eq if !r_iv.is_empty() => cur.intersect(r_iv),
                BinOp::Ne if !r_iv.is_empty() && r_iv.lo == r_iv.hi => {
                    if cur.lo == r_iv.lo {
                        Interval::new(cur.lo.saturating_add(1), cur.hi)
                    } else if cur.hi == r_iv.hi {
                        Interval::new(cur.lo, cur.hi.saturating_sub(1))
                    } else {
                        cur
                    }
                }
                _ => cur,
            };
            state.intervals[lid] = refined;
            if eff_op == BinOp::Lt {
                if let ExprKind::Op(Op::Len, len_args) = &rhs.kind {
                    if let ExprKind::Local(list_id) = len_args[0].expr.kind {
                        if matches!(len_args[0].expr.ty, Ty::List(_)) {
                            state.lt_len.insert((lid, list_id));
                        }
                    }
                }
            }
        }
        if let ExprKind::Local(rid) = rhs.kind {
            let cur = state.intervals[rid];
            let refined = match eff_op {
                BinOp::Gt if !l_iv.is_empty() => cur.intersect(Interval::new(i128::MIN, l_iv.hi.saturating_sub(1))),
                BinOp::Ge if !l_iv.is_empty() => cur.intersect(Interval::new(i128::MIN, l_iv.hi)),
                BinOp::Lt if !l_iv.is_empty() => cur.intersect(Interval::new(l_iv.lo.saturating_add(1), i128::MAX)),
                BinOp::Le if !l_iv.is_empty() => cur.intersect(Interval::new(l_iv.lo, i128::MAX)),
                BinOp::Eq if !l_iv.is_empty() => cur.intersect(l_iv),
                _ => cur,
            };
            state.intervals[rid] = refined;
        }
    }
}

/// Counts guaranteed `list_id.push(...)` calls per iteration in a `ForRange` body
/// (stops if control flow might skip the rest of the body).
fn count_unconditional_pushes(stmts: &[Stmt], list_id: LocalId, state: &State, f: &Func) -> i128 {
    let mut total: i128 = 0;
    for s in stmts {
        match s {
            Stmt::Expr(Expr { kind: ExprKind::Op(Op::Push, args), .. })
                if matches!(args.first().map(|a| &a.expr.kind), Some(ExprKind::Local(id)) if *id == list_id) =>
            {
                total += 1;
            }
            Stmt::ForRange { lo, hi, inclusive, body, .. } => {
                let lo_iv = eval_interval_readonly(lo, state, f);
                let hi_iv = eval_interval_readonly(hi, state, f);
                if !lo_iv.is_empty() && !hi_iv.is_empty() {
                    if let Some(d) = hi_iv.lo.checked_sub(lo_iv.hi) {
                        let trips = (if *inclusive { d.saturating_add(1) } else { d }).max(0);
                        total = total.saturating_add(
                            trips.saturating_mul(count_unconditional_pushes(body, list_id, state, f)),
                        );
                    }
                }
            }
            Stmt::If { .. } | Stmt::While { .. } | Stmt::Match { .. } | Stmt::Return(_) | Stmt::Break | Stmt::Continue => {
                break;
            }
            _ => {}
        }
    }
    total
}
