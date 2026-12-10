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

// Unit eigenvectors as the columns of a matrix, one for each of
// `values`, the eigenvalues in eigenvalues()'s order. A matrix short of
// eigenvectors repeats one, as MATLAB does.
Value eigenvectors(const Value &a, const QList<Number> &values, int position = -1);

// a = u s v' with u and v orthogonal and s diagonal, the singular values
// on it from the largest down.
struct Svd
{
    Value u;
    Value s;
    Value v;
};
Svd svd(const Value &a);
QList<Number> singularValues(const Value &a);
// a = q r, q orthogonal, r upper triangular.
std::pair<Value, Value> qr(const Value &a);
// p a = l u, l unit lower triangular, u upper triangular, p a
// permutation, by elimination with the largest pivots.
struct Lu
{
    Value l;
    Value u;
    Value p;
};
Lu lu(const Value &a);
// An orthonormal basis of the vectors a takes to zero, as columns.
Value nullSpace(const Value &a);
Value pseudoInverse(const Value &a);
// The largest singular value over the smallest; Inf for a singular one.
Number condition(const Value &a);
// Every element of a times b, in a's layout.
Value kron(const Value &a, const Value &b);
// e to the power of a square matrix.
Value exponential(const Value &a, int position = -1);

} // namespace Linear
