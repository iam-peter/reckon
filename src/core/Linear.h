#pragma once

#include "Value.h"

// Matrix algebra on Values, for * \ / ^ of arrays and functions such as
// inv and eig. Numbers count as 1×1 matrices. Each throws CalcError at
// `position` for shapes that do not fit and for singular matrices.
namespace Linear {

Value multiply(const Value &a, const Value &b, int position = -1);
Value transpose(const Value &a);
Value identity(qsizetype n);
// x with a x = b: by elimination for a square a, else in the least
// squares sense when a has more rows than columns.
Value solve(const Value &a, const Value &b, int position = -1);
// x with x b = a.
Value divideRight(const Value &a, const Value &b, int position = -1);
Value inverse(const Value &a, int position = -1);
Number determinant(const Value &a, int position = -1);
// a times itself n times; n may be negative, but must be whole.
Value power(const Value &a, Number n, int position = -1);
// The reduced row echelon form.
Value rref(const Value &a);
qsizetype rank(const Value &a);
Number trace(const Value &a, int position = -1);
// The eigenvalues from the smallest up. Complex ones are an error, as
// reckon has no complex numbers.
QList<Number> eigenvalues(const Value &a, int position = -1);
// The largest singular value of a matrix, a vector's length.
Number norm(const Value &a);

} // namespace Linear
