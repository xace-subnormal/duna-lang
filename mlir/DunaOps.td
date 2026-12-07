// Dialecto MLIR "duna": tuberías de Duna (range |> map |> filter |> sum) como
// operaciones de alto nivel, para fusionarlas y paralelizarlas antes de bajar a LLVM.
include "mlir/IR/OpBase.td"
include "mlir/IR/AttrTypeBase.td"
include "mlir/IR/DialectBase.td"
include "mlir/Interfaces/SideEffectInterfaces.td"
include "mlir/Interfaces/ControlFlowInterfaces.td"

def Duna_Dialect : Dialect {
  let name = "duna";
  let cppNamespace = "::duna";
  let summary = "Tuberías de Duna";
  let useDefaultTypePrinterParser = 1;
}

class Duna_Type<string name, string mnemonic_> : TypeDef<Duna_Dialect, name> {
  let mnemonic = mnemonic_;
}

// Un flujo: una secuencia de valores que nunca se guarda en memoria.
def Duna_StreamType : Duna_Type<"Stream", "stream"> {
  let parameters = (ins "::mlir::Type":$elem);
  let assemblyFormat = "`<` $elem `>`";
}

class Duna_Op<string mnemonic, list<Trait> traits = []> : Op<Duna_Dialect, mnemonic, traits>;

def Duna_RangeOp : Duna_Op<"range", [Pure]> {
  let summary = "los enteros de lo a hi (sin hi)";
  let arguments = (ins I64:$lo, I64:$hi);
  let results = (outs Duna_StreamType:$out);
  let assemblyFormat = "$lo `,` $hi attr-dict `:` type($out)";
}

def Duna_YieldOp : Duna_Op<"yield", [Pure, Terminator]> {
  let arguments = (ins AnyType:$value);
  let assemblyFormat = "$value attr-dict `:` type($value)";
}

def Duna_MapOp : Duna_Op<"map", [Pure, SingleBlock]> {
  let summary = "aplica la región a cada elemento";
  let arguments = (ins Duna_StreamType:$in);
  let results = (outs Duna_StreamType:$out);
  let regions = (region SizedRegion<1>:$body);
  let assemblyFormat = "$in attr-dict `:` type($in) `->` type($out) $body";
  let hasCanonicalizer = 1;
}

def Duna_FilterOp : Duna_Op<"filter", [Pure, SingleBlock]> {
  let summary = "deja pasar los elementos para los que la región da true";
  let arguments = (ins Duna_StreamType:$in);
  let results = (outs Duna_StreamType:$out);
  let regions = (region SizedRegion<1>:$body);
   let assemblyFormat = "$in attr-dict `:` type($in) `->` type($out) $body";
}

def Duna_SumOp : Duna_Op<"sum", [Pure]> {
  let arguments = (ins Duna_StreamType:$in);
  let results = (outs AnyType:$out);
  let assemblyFormat = "$in attr-dict `:` type($in) `->` type($out)";
}

def Duna_CountOp : Duna_Op<"count", [Pure]> {
  let arguments = (ins Duna_StreamType:$in);
  let results = (outs I64:$out);
  let assemblyFormat = "$in attr-dict `:` type($in)";
}

// fold(s, init, (acc, x) => ...): la región recibe el acumulador y el elemento. No
// se supone asociativa, así que --duna-lower la baja a un bucle secuencial (scf.for).
def Duna_FoldOp : Duna_Op<"fold", [Pure, SingleBlock]> {
  let arguments = (ins Duna_StreamType:$in, AnyType:$init);
  let results = (outs AnyType:$out);
  let regions = (region SizedRegion<1>:$body);
  let assemblyFormat = "$in `,` $init attr-dict `:` type($in) `,` type($init) `->` type($out) $body";
}

// Experimental (dunac mlir --experimental): min/max de un flujo. En float, como
// llvm.minnum/maxnum (un NaN da el otro valor); un flujo vacío llama a
// duna_panic_empty(line, "min"), como dunac run. No son Pure: pueden terminar el
// programa.
class Duna_ExtremumOp<string mnemonic> : Duna_Op<mnemonic> {
  let arguments = (ins Duna_StreamType:$in, I64Attr:$line);
  let results = (outs AnyType:$out);
  let assemblyFormat = "$in attr-dict `:` type($in) `->` type($out)";
}
def Duna_MinOp : Duna_ExtremumOp<"min">;
def Duna_MaxOp : Duna_ExtremumOp<"max">;

// Experimental (dunac mlir --experimental): los elementos de un slice de Duna, que
// llega como { ptr, i64 } (puntero y largo, los elementos seguidos). --duna-lower
// lee cada uno con getelementptr + load dentro del bucle.
def Duna_FromOp : Duna_Op<"from", [Pure]> {
  let summary = "los elementos de un slice";
  let arguments = (ins AnyType:$ptr, I64:$len);
  let results = (outs Duna_StreamType:$out);
  let assemblyFormat = "$ptr `,` $len attr-dict `:` type($ptr) `->` type($out)";
}
