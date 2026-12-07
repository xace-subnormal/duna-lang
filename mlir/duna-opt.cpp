// duna-opt: el dialecto "duna" con sus pases, más los dialectos y pases de MLIR.
//
//   --duna-fuse    funde map tras map en un solo map (una pasada por elemento)
//   --duna-lower   baja sum/count de una tubería a scf.parallel con reducción:
//                  cada elemento se calcula por separado (los filter son scf.if),
//                  así que el bucle se puede repartir entre hilos (scf-to-openmp)
//                  o volver secuencial (scf-to-cf). fold baja a scf.for: su función
//                  no tiene por qué ser asociativa, así que va en orden.
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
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
        r.insert<scf::SCFDialect, arith::ArithDialect>();
    }

    static Value zero(OpBuilder& b, Location l, Type t) {
        if (isa<FloatType>(t)) return b.create<arith::ConstantOp>(l, b.getFloatAttr(t, 0.0));
        return b.create<arith::ConstantOp>(l, b.getIntegerAttr(t, 0));
    }
    static Value add(OpBuilder& b, Location l, Value x, Value y) {
        if (isa<FloatType>(x.getType())) return b.create<arith::AddFOp>(l, x, y);
        return b.create<arith::AddIOp>(l, x, y);
    }

    // El valor del elemento v desde la etapa k (los filter son scf.if): `leaf` lo da
    // cuando pasa todas las etapas y `skip` cuando un filter lo descarta.
    static Value contribution(OpBuilder& b, Location l, ArrayRef<Operation*> stages, size_t k, Value v, Type acc,
                              function_ref<Value(OpBuilder&, Value)> leaf, function_ref<Value(OpBuilder&)> skip) {
        for (; k < stages.size(); k++) {
            if (auto m = dyn_cast<duna::MapOp>(stages[k])) {
                v = inlineBody(b, m.getBody(), v);
                continue;
            }
            auto f = cast<duna::FilterOp>(stages[k]);
            Value c = inlineBody(b, f.getBody(), v);
            auto ifOp = b.create<scf::IfOp>(l, TypeRange{acc}, c, true, true);
            {
                OpBuilder::InsertionGuard g(b);
                b.setInsertionPointToStart(ifOp.thenBlock());
                Value r = contribution(b, l, stages, k + 1, v, acc, leaf, skip);
                b.create<scf::YieldOp>(l, r);
                b.setInsertionPointToStart(ifOp.elseBlock());
                b.create<scf::YieldOp>(l, skip(b));
            }
            return ifOp.getResult(0);
        }
        return leaf(b, v);
    }

    void runOnOperation() override {
        SmallVector<Operation*> terminals;
        getOperation()->walk([&](Operation* op) {
            if (isa<duna::SumOp, duna::CountOp, duna::FoldOp>(op)) terminals.push_back(op);
        });
        for (Operation* t : terminals) {
            // Recorre la tubería hacia atrás hasta el range.
            SmallVector<Operation*> stages;
            Value s = t->getOperand(0);
            duna::RangeOp range;
            while (true) {
                Operation* d = s.getDefiningOp();
                if (!d) break;
                if (auto r = dyn_cast<duna::RangeOp>(d)) {
                    range = r;
                    break;
                }
                if (!isa<duna::MapOp, duna::FilterOp>(d)) break;
                stages.insert(stages.begin(), d);
                s = d->getOperand(0);
            }
            if (!range) {
                t->emitError("duna-lower: la tubería debe empezar con range");
                return signalPassFailure();
            }
            OpBuilder b(t);
            Location l = t->getLoc();
            Type acc = t->getResult(0).getType();
            bool count = isa<duna::CountOp>(t);
            auto idx = b.getIndexType();
            Value lo = b.create<arith::IndexCastOp>(l, idx, range.getLo());
            Value hi = b.create<arith::IndexCastOp>(l, idx, range.getHi());
            Value hiOk = b.create<arith::MaxSIOp>(l, hi, lo);  // range vacío si hi < lo
            Value one = b.create<arith::ConstantIndexOp>(l, 1);
            Value result;
            if (auto fold = dyn_cast<duna::FoldOp>(t)) {
                auto loop = b.create<scf::ForOp>(
                    l, lo, hiOk, one, ValueRange{fold.getInit()},
                    [&](OpBuilder& nb, Location loc, Value iv, ValueRange iter) {
                        Value i = nb.create<arith::IndexCastOp>(loc, nb.getI64Type(), iv);
                        Value a = iter[0];
                        Value r = contribution(
                            nb, loc, stages, 0, i, acc,
                            [&](OpBuilder& ib, Value v) {
                                return inlineBody(ib, fold.getBody(), SmallVector<Value, 2>{a, v});
                            },
                            [&](OpBuilder&) { return a; });
                        nb.create<scf::YieldOp>(loc, r);
                    });
                result = loop.getResult(0);
            } else {
                Value init = zero(b, l, acc);
                auto par = b.create<scf::ParallelOp>(
                    l, ValueRange{lo}, ValueRange{hiOk}, ValueRange{one}, ValueRange{init},
                    [&](OpBuilder& nb, Location loc, ValueRange ivs, ValueRange) {
                        Value i = nb.create<arith::IndexCastOp>(loc, nb.getI64Type(), ivs[0]);
                        Value v = contribution(
                            nb, loc, stages, 0, i, acc,
                            [&](OpBuilder& ib, Value x) -> Value {
                                if (count) return ib.create<arith::ConstantOp>(loc, ib.getI64IntegerAttr(1));
                                return x;
                            },
                            [&](OpBuilder& ib) { return zero(ib, loc, acc); });
                        auto red = nb.create<scf::ReduceOp>(loc, ValueRange{v});
                        Block& rb = red.getReductions()[0].front();
                        OpBuilder rbld = OpBuilder::atBlockEnd(&rb);
                        rbld.create<scf::ReduceReturnOp>(loc, add(rbld, loc, rb.getArgument(0), rb.getArgument(1)));
                    });
                result = par.getResult(0);
            }
            t->getResult(0).replaceAllUsesWith(result);
            t->erase();
            // Las etapas quedaron sin uso.
            for (auto it = stages.rbegin(); it != stages.rend(); ++it)
                if ((*it)->use_empty()) (*it)->erase();
            if (range->use_empty()) range->erase();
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
