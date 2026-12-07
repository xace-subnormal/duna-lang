// dialecto duna generado por dunac; se baja con:
//   duna-opt --duna-fuse --duna-lower --convert-scf-to-cf --convert-to-llvm --reconcile-unrealized-casts
  // fn abs_c: es extern
  // fn raiz: usa valores que pueden ser errores
  // fn texto: usa el tipo string
  // fn sobre_slice: usa el slice []int, que es experimental (actívalo con dunac mlir --experimental)
  // fn mismo: devuelve un slice
  // fn con_else: usa else con errores
  // fn crea: usa una expresión que el dialecto no representa
  // fn largo: usa el tipo Vec2
  // fn crea2: crea structs o llama parámetros función
  // fn aplicar: recibe funciones
  // fn llama_extern: usa unsafe
  // fn pares: usa 'zip' en una tubería
