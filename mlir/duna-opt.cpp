// duna-opt: el dialecto "duna" con sus pases, más los dialectos y pases de MLIR.
//
//   --duna-fuse    funde map tras map en un solo map (una pasada por elemento)
//   --duna-lower   baja sum/count de una tubería a scf.parallel con reducción:
//                  cada elemento se calcula por separado (los filter son scf.if),
//                  así que el bucle se puede repartir entre hilos (scf-to-openmp)
//                  o volver secuencial (scf-to-cf). fold baja a scf.for: su función
//                  no tiene por qué ser asociativa, así que va en orden.
//                  Experimental: min/max también bajan a scf.parallel (con NaN o el
//                  extremo del entero como neutro, y una cuenta para saber si el
//                  flujo estaba vacío: entonces llaman a duna_panic_empty). Una
//                  tubería puede empezar en un slice (duna.from): cada vuelta lee su
//                  elemento con getelementptr + load. Un fold marcado {parallel}
//                  cuya región es acc ⊕ g(x) (⊕ en +, *, min, max de enteros) también
//                  va en scf.parallel: g(x) por elemento, reducido con ⊕ desde su neutro.
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/LLVMIR/FunctionCallUtils.h"
#include "mlir/Dialect/LLVMIR/LLVMDialect.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/DialectImplementation.h"
#include "mlir/IR/IRMapping.h"
#include "mlir/IR/OpImplementation.h"
#include "mlir/IR/PatternMatch.h"
#include "mlir/InitAllDialects.h"
#include "mlir/InitAllPasses.h"
#include "mlir/InitAllExtensions.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"
#include "mlir/Pass/Pass.h"
#include "mlir/Tools/mlir-opt/MlirOptMain.h"
#include "mlir/Transforms/GreedyPatternRewriteDriver.h"
#include "llvm/ADT/TypeSwitch.h"

#include "DunaDialect.h.inc"
#define GET_TYPEDEF_CLASSES
#include "DunaTypes.h.inc"
#define GET_OP_CLASSES
#include "DunaOps.h.inc"

using namespace mlir;

#include "DunaDialect.cpp.inc"
#define GET_TYPEDEF_CLASSES
#include "DunaTypes.cpp.inc"
#define GET_OP_CLASSES
#include "DunaOps.cpp.inc"

void duna::DunaDialect::initialize() {
    addTypes<
#define GET_TYPEDEF_LIST
#include "DunaTypes.cpp.inc"
        >();
    addOperations<
#define GET_OP_LIST
#include "DunaOps.cpp.inc"
        >();
}

// Copia el cuerpo de una región en el lugar actual del builder, con sus argumentos
// reemplazados por `args`; devuelve el valor que entrega su yield.
static Value inlineBody(OpBuilder& b, Region& r, ValueRange args) {
    IRMapping m;
    Block& blk = r.front();
    for (auto [a, v] : llvm::zip_equal(blk.getArguments(), args)) m.map(a, v);
    for (Operation& op : blk.without_terminator()) b.clone(op, m);
    return m.lookupOrDefault(cast<duna::YieldOp>(blk.getTerminator()).getValue());
}

// map(map(s, f), g)  →  map(s, g ∘ f)
struct FuseMaps : OpRewritePattern<duna::MapOp> {
    using OpRewritePattern::OpRewritePattern;
    LogicalResult matchAndRewrite(duna::MapOp outer, PatternRewriter& rw) const override {
        auto inner = outer.getIn().getDefiningOp<duna::MapOp>();
        if (!inner || !inner->hasOneUse()) return failure();
        auto fused = rw.create<duna::MapOp>(outer.getLoc(), outer.getOut().getType(), inner.getIn());
        auto inTy = cast<duna::StreamType>(inner.getIn().getType()).getElem();
        Block* blk = rw.createBlock(&fused.getBody(), {}, {inTy}, {outer.getLoc()});
        rw.setInsertionPointToStart(blk);
        Value mid = inlineBody(rw, inner.getBody(), blk->getArgument(0));
        Value res = inlineBody(rw, outer.getBody(), mid);
        rw.create<duna::YieldOp>(outer.getLoc(), res);
        rw.replaceOp(outer, fused.getOut());
        rw.eraseOp(inner);
        return success();
    }
};

void duna::MapOp::getCanonicalizationPatterns(RewritePatternSet& p, MLIRContext* ctx) { p.add<FuseMaps>(ctx); }

struct FusePass : PassWrapper<FusePass, OperationPass<>> {
    MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(FusePass)
    StringRef getArgument() const override { return "duna-fuse"; }
    StringRef getDescription() const override { return "funde map consecutivos"; }
    void runOnOperation() override {
        RewritePatternSet p(&getContext());
        p.add<FuseMaps>(&getContext());
        if (failed(applyPatternsGreedily(getOperation(), std::move(p)))) signalPassFailure();
    }
};

// sum/count(range |> etapas) → scf.parallel con reducción; fold(...) → scf.for.
struct LowerPass : PassWrapper<LowerPass, OperationPass<>> {
    MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(LowerPass)
    StringRef getArgument() const override { return "duna-lower"; }
    StringRef getDescription() const override { return "baja las tuberías de duna a scf.parallel"; }
    void getDependentDialects(DialectRegistry& r) const override {
        r.insert<scf::SCFDialect, arith::ArithDialect, LLVM::LLVMDialect>();
    }

    static Value zero(OpBuilder& b, Location l, Type t) {
        if (isa<FloatType>(t)) return b.create<arith::ConstantOp>(l, b.getFloatAttr(t, 0.0));
        return b.create<arith::ConstantOp>(l, b.getIntegerAttr(t, 0));
    }
    static Value add(OpBuilder& b, Location l, Value x, Value y) {
        if (isa<FloatType>(x.getType())) return b.create<arith::AddFOp>(l, x, y);
        return b.create<arith::AddIOp>(l, x, y);
    }

    // El neutro de min/max: en float, NaN (minnum/maxnum dan el otro valor, así que
    // un flujo de puros NaN sigue dando NaN, como en dunac run); en enteros, el
    // extremo opuesto. En Duna, i8 es siempre u8: sin signo.
    static Value neutral(OpBuilder& b, Location l, Type t, bool isMin) {
        if (auto f = dyn_cast<FloatType>(t))
            return b.create<arith::ConstantOp>(l, b.getFloatAttr(t, APFloat::getNaN(f.getFloatSemantics())));
        unsigned w = t.getIntOrFloatBitWidth();
        APInt v = w == 8 ? (isMin ? APInt::getMaxValue(w) : APInt::getMinValue(w))
                         : (isMin ? APInt::getSignedMaxValue(w) : APInt::getSignedMinValue(w));
        return b.create<arith::ConstantOp>(l, b.getIntegerAttr(t, v));
    }
    // min/max de dos valores, como CG::minmax. En enteros, cmpi + select: es la forma
    // que --convert-scf-to-openmp reconoce como reducción.
    static Value pick(OpBuilder& b, Location l, Value x, Value y, bool isMin) {
        Type t = x.getType();
        if (isa<FloatType>(t)) {
            if (isMin) return b.create<arith::MinNumFOp>(l, x, y);
            return b.create<arith::MaxNumFOp>(l, x, y);
        }
        bool u = t.getIntOrFloatBitWidth() == 8;
        using P = arith::CmpIPredicate;
        P p = isMin ? (u ? P::ult : P::slt) : (u ? P::ugt : P::sgt);
        Value c = b.create<arith::CmpIOp>(l, p, x, y);
        return b.create<arith::SelectOp>(l, c, x, y);
    }
    // Si n == 0, llama a duna_panic_empty(line, what), como dunac run.
    static void panicIfEmpty(OpBuilder& b, Location l, Operation* t, Value n, StringRef what) {
        auto mod = t->getParentOfType<ModuleOp>();
        MLIRContext* ctx = b.getContext();
        auto ptr = LLVM::LLVMPointerType::get(ctx);
        auto fn = LLVM::lookupOrCreateFn(b, mod, "duna_panic_empty", {b.getI64Type(), ptr}, LLVM::LLVMVoidType::get(ctx));
        std::string name = ("duna_vacio_" + what).str();
        auto g = mod.lookupSymbol<LLVM::GlobalOp>(name);
        if (!g) {
            OpBuilder mb = OpBuilder::atBlockBegin(mod.getBody());
            std::string str = what.str();
            str.push_back('\0');
            g = mb.create<LLVM::GlobalOp>(l, LLVM::LLVMArrayType::get(mb.getI8Type(), str.size()), true,
                                          LLVM::Linkage::Internal, name, mb.getStringAttr(str));
        }
        Value z = zero(b, l, b.getI64Type());
        Value empty = b.create<arith::CmpIOp>(l, arith::CmpIPredicate::eq, n, z);
        auto ifOp = b.create<scf::IfOp>(l, empty, false);
        OpBuilder::InsertionGuard guard(b);
        b.setInsertionPointToStart(ifOp.thenBlock());
        Value line = b.create<arith::ConstantOp>(l, b.getI64IntegerAttr(t->getAttrOfType<IntegerAttr>("line").getInt()));
        Value addr = b.create<LLVM::AddressOfOp>(l, g);
        b.create<LLVM::CallOp>(l, *fn, ValueRange{line, addr});
    }

    // Experimental: un fold marcado {parallel} cuya región es acc ⊕ g(x), con ⊕ en
    // addi, muli, min o max de enteros y acc usado solo ahí: devuelve la operación ⊕.
    static Operation* assocCombiner(duna::FoldOp f) {
        if (!f->hasAttr("parallel")) return nullptr;
        Block& blk = f.getBody().front();
        Value acc = blk.getArgument(0);
        if (!isa<IntegerType>(acc.getType()) || !acc.hasOneUse()) return nullptr;
        Operation* c = cast<duna::YieldOp>(blk.getTerminator()).getValue().getDefiningOp();
        if (!c || c->getBlock() != &blk || *acc.getUsers().begin() != c) return nullptr;
        if (!isa<arith::AddIOp, arith::MulIOp, arith::MinSIOp, arith::MaxSIOp, arith::MinUIOp, arith::MaxUIOp>(c))
            return nullptr;
        return c;
    }
    static bool combMin(Operation* c) { return isa<arith::MinSIOp, arith::MinUIOp>(c); }
    static bool combExtremum(Operation* c) {
        return isa<arith::MinSIOp, arith::MaxSIOp, arith::MinUIOp, arith::MaxUIOp>(c);
    }
    // El neutro de ⊕: 0 para +, 1 para *, el extremo opuesto para min/max.
    static Value combNeutral(OpBuilder& b, Location l, Operation* c, Type t) {
        if (isa<arith::AddIOp>(c)) return zero(b, l, t);
        if (isa<arith::MulIOp>(c)) return b.create<arith::ConstantOp>(l, b.getIntegerAttr(t, 1));
        return neutral(b, l, t, combMin(c));
    }
    // x ⊕ y (min/max con cmpi + select, que OpenMP reconoce como reducción).
    static Value combine(OpBuilder& b, Location l, Operation* c, Value x, Value y) {
        if (isa<arith::AddIOp>(c)) return b.create<arith::AddIOp>(l, x, y);
        if (isa<arith::MulIOp>(c)) return b.create<arith::MulIOp>(l, x, y);
        return pick(b, l, x, y, combMin(c));
    }

    using Vals = SmallVector<Value, 2>;

    // Los valores del elemento v desde la etapa k (los filter son scf.if): `leaf` los
    // da cuando pasa todas las etapas y `skip` cuando un filter lo descarta.
    static Vals contribution(OpBuilder& b, Location l, ArrayRef<Operation*> stages, size_t k, Value v, TypeRange accs,
                             function_ref<Vals(OpBuilder&, Value)> leaf, function_ref<Vals(OpBuilder&)> skip) {
        for (; k < stages.size(); k++) {
            if (auto m = dyn_cast<duna::MapOp>(stages[k])) {
                v = inlineBody(b, m.getBody(), v);
                continue;
            }
            auto f = cast<duna::FilterOp>(stages[k]);
            Value c = inlineBody(b, f.getBody(), v);
            auto ifOp = b.create<scf::IfOp>(l, accs, c, true, true);
            {
                OpBuilder::InsertionGuard g(b);
                b.setInsertionPointToStart(ifOp.thenBlock());
                b.create<scf::YieldOp>(l, contribution(b, l, stages, k + 1, v, accs, leaf, skip));
                b.setInsertionPointToStart(ifOp.elseBlock());
                b.create<scf::YieldOp>(l, skip(b));
            }
            return Vals(ifOp.getResults());
        }
        return leaf(b, v);
    }

    void runOnOperation() override {
        SmallVector<Operation*> terminals;
        getOperation()->walk([&](Operation* op) {
            if (isa<duna::SumOp, duna::CountOp, duna::FoldOp, duna::MinOp, duna::MaxOp>(op)) terminals.push_back(op);
        });
        for (Operation* t : terminals) {
            // Recorre la tubería hacia atrás hasta el origen: un range o un slice (from).
            SmallVector<Operation*> stages;
            Value s = t->getOperand(0);
            Operation* src = nullptr;
            while (true) {
                Operation* d = s.getDefiningOp();
                if (!d) break;
                if (isa<duna::RangeOp, duna::FromOp>(d)) {
                    src = d;
                    break;
                }
                if (!isa<duna::MapOp, duna::FilterOp>(d)) break;
                stages.insert(stages.begin(), d);
                s = d->getOperand(0);
            }
            if (!src) {
                t->emitError("duna-lower: la tubería debe empezar con range o con un slice");
                return signalPassFailure();
            }
            OpBuilder b(t);
            Location l = t->getLoc();
            Type acc = t->getResult(0).getType();
            bool count = isa<duna::CountOp>(t);
            auto idx = b.getIndexType();
            auto range = dyn_cast<duna::RangeOp>(src);
            auto from = dyn_cast<duna::FromOp>(src);
            Value lo = range ? b.create<arith::IndexCastOp>(l, idx, range.getLo()).getResult()
                             : b.create<arith::ConstantIndexOp>(l, 0).getResult();
            Value hi = b.create<arith::IndexCastOp>(l, idx, range ? range.getHi() : from.getLen());
            Value hiOk = b.create<arith::MaxSIOp>(l, hi, lo);  // range vacío si hi < lo
            // El elemento de la vuelta iv: el número mismo (range) o el iv-ésimo del slice.
            auto element = [&](OpBuilder& nb, Location loc, Value iv) -> Value {
                Value i = nb.create<arith::IndexCastOp>(loc, nb.getI64Type(), iv);
                if (range) return i;
                Type et = cast<duna::StreamType>(from.getOut().getType()).getElem();
                Value p = nb.create<LLVM::GEPOp>(loc, from.getPtr().getType(), et, from.getPtr(), ValueRange{i});
                return nb.create<LLVM::LoadOp>(loc, et, p);
            };
            Value one = b.create<arith::ConstantIndexOp>(l, 1);
            Value result;
            bool extremum = isa<duna::MinOp, duna::MaxOp>(t), isMin = isa<duna::MinOp>(t);
            Type i64 = b.getI64Type();
            auto fold = dyn_cast<duna::FoldOp>(t);
            Operation* comb = fold ? assocCombiner(fold) : nullptr;
            // fold, y min/max de float, van en orden (scf.for): fold porque su función
            // no tiene por qué ser asociativa (salvo el experimental acc ⊕ g(x), que va
            // en paralelo); min/max de float porque la reducción de OpenMP no salta los
            // NaN como minnum/maxnum.
            if ((fold && !comb) || (extremum && isa<FloatType>(acc))) {
                Vals init;
                if (fold) init = {fold.getInit()};
                else init = {neutral(b, l, acc, isMin), zero(b, l, i64)};
                SmallVector<Type, 2> accs;
                for (Value v : init) accs.push_back(v.getType());
                auto loop = b.create<scf::ForOp>(
                    l, lo, hiOk, one, init, [&](OpBuilder& nb, Location loc, Value iv, ValueRange iter) {
                        Value i = element(nb, loc, iv);
                        Vals r = contribution(
                            nb, loc, stages, 0, i, accs,
                            [&](OpBuilder& ib, Value v) -> Vals {
                                if (fold) return {inlineBody(ib, fold.getBody(), SmallVector<Value, 2>{iter[0], v})};
                                Value c1 = ib.create<arith::ConstantOp>(loc, ib.getI64IntegerAttr(1));
                                return {pick(ib, loc, iter[0], v, isMin), ib.create<arith::AddIOp>(loc, iter[1], c1)};
                            },
                            [&](OpBuilder&) { return Vals(iter); });
                        nb.create<scf::YieldOp>(loc, r);
                    });
                result = loop.getResult(0);
                if (extremum) panicIfEmpty(b, l, t, loop.getResult(1), isMin ? "min" : "max");
            } else {
                // sum/count: un acumulador que suma. min/max de enteros: el extremo y
                // una cuenta (para saber si el flujo estaba vacío).
                SmallVector<Type, 2> accs{acc};
                Vals init{comb ? combNeutral(b, l, comb, acc) : extremum ? neutral(b, l, acc, isMin) : zero(b, l, acc)};
                if (extremum) {
                    accs.push_back(i64);
                    init.push_back(zero(b, l, i64));
                }
                auto par = b.create<scf::ParallelOp>(
                    l, ValueRange{lo}, ValueRange{hiOk}, ValueRange{one}, init,
                    [&](OpBuilder& nb, Location loc, ValueRange ivs, ValueRange) {
                        Value i = element(nb, loc, ivs[0]);
                        Vals v = contribution(
                            nb, loc, stages, 0, i, accs,
                            [&](OpBuilder& ib, Value x) -> Vals {
                                if (count) return {ib.create<arith::ConstantOp>(loc, ib.getI64IntegerAttr(1))};
                                // acc ⊕ g(x) con acc = neutro: g(x).
                                if (comb)
                                    return {inlineBody(ib, fold.getBody(),
                                                       SmallVector<Value, 2>{combNeutral(ib, loc, comb, acc), x})};
                                if (extremum) return {x, ib.create<arith::ConstantOp>(loc, ib.getI64IntegerAttr(1))};
                                return {x};
                            },
                            [&](OpBuilder& ib) -> Vals {
                                if (comb) return {combNeutral(ib, loc, comb, acc)};
                                if (extremum) return {neutral(ib, loc, acc, isMin), zero(ib, loc, i64)};
                                return {zero(ib, loc, acc)};
                            });
                        auto red = nb.create<scf::ReduceOp>(loc, ValueRange(v));
                        for (size_t k = 0; k < v.size(); k++) {
                            Block& rb = red.getReductions()[k].front();
                            OpBuilder rbld = OpBuilder::atBlockEnd(&rb);
                            Value x = rb.getArgument(0), y = rb.getArgument(1);
                            Value r = comb                     ? combine(rbld, loc, comb, x, y)
                                      : extremum && k == 0 ? pick(rbld, loc, x, y, isMin)
                                                           : add(rbld, loc, x, y);
                            rbld.create<scf::ReduceReturnOp>(loc, r);
                        }
                    });
                result = par.getResult(0);
                // El valor inicial del fold entra una sola vez: init ⊕ (⊕ de todos).
                if (comb) result = combine(b, l, comb, fold.getInit(), result);
                if (extremum) panicIfEmpty(b, l, t, par.getResult(1), isMin ? "min" : "max");
            }
            t->getResult(0).replaceAllUsesWith(result);
            t->erase();
            // Las etapas quedaron sin uso.
            for (auto it = stages.rbegin(); it != stages.rend(); ++it)
                if ((*it)->use_empty()) (*it)->erase();
            if (src->use_empty()) src->erase();
        }
    }
};

int main(int argc, char** argv) {
    DialectRegistry registry;
    registerAllDialects(registry);
    registerAllExtensions(registry);
    registry.insert<duna::DunaDialect>();
    registerAllPasses();
    PassRegistration<FusePass>();
    PassRegistration<LowerPass>();
    return asMainReturnCode(MlirOptMain(argc, argv, "duna-opt: dialecto duna y pases de MLIR\n", registry));
}
