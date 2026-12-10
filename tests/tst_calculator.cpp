#include "core/Calculator.h"
#include "core/CurrencyRates.h"
#include "core/Figure.h"
#include "core/ScriptEngine.h"
#include "core/ScriptLibrary.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

namespace {

QString resultAt(const Calculator &calc, int row)
{
    return calc.history()->resultAt(row);
}

QString errorAt(const Calculator &calc, int row)
{
    return calc.history()->data(calc.history()->index(row), HistoryModel::ErrorRole).toString();
}

QVariant roleAt(const Calculator &calc, int row, int role)
{
    return calc.history()->data(calc.history()->index(row), role);
}

} // namespace

class TestCalculator : public QObject
{
    Q_OBJECT

private slots:
    void evaluatesIntoHistory()
    {
        Calculator calc;
        QVERIFY(calc.evaluate(u"1 + 2"_s));
        QCOMPARE(calc.history()->count(), 1);
        QCOMPARE(calc.history()->resultAt(0), u"3"_s);
        QCOMPARE(calc.ans(), u"3"_s);
        QVERIFY(calc.evaluate(u"ans * 2"_s));
        QCOMPARE(calc.ans(), u"6"_s);
        QVERIFY(!calc.evaluate(u"1 / 0"_s));
        QCOMPARE(calc.history()->data(calc.history()->index(2), HistoryModel::ErrorRole).toString(),
                 u"Division by zero"_s);
        QCOMPARE(calc.history()->data(calc.history()->index(2), HistoryModel::ErrorPositionRole).toInt(), 2);
        // The failed expression leaves ans alone and empty input is ignored.
        QCOMPARE(calc.ans(), u"6"_s);
        QVERIFY(!calc.evaluate(u"   "_s));
        QCOMPARE(calc.history()->count(), 3);
        QCOMPARE(calc.history()->expressions(), (QStringList{u"1 / 0"_s, u"ans * 2"_s, u"1 + 2"_s}));
    }

    void definitionsShowAsThemselves()
    {
        Calculator calc;
        QVERIFY(calc.evaluate(u"f(x) = 2 x"_s));
        QCOMPARE(calc.history()->resultAt(0), u"f(x) = 2 x"_s);
        QCOMPARE(calc.userFunctions()->count(), 1);
        QCOMPARE(calc.userFunctions()->data(calc.userFunctions()->index(0), NameListModel::ValueRole).toString(),
                 u"f(x)"_s);
        QVERIFY(calc.evaluate(u"f(4)"_s));
        QCOMPARE(calc.ans(), u"8"_s);
        // Removing the function removes the entry defining it.
        calc.removeUserFunction(u"f"_s);
        QCOMPARE(calc.userFunctions()->count(), 0);
        QCOMPARE(calc.history()->count(), 1);
        QCOMPARE(errorAt(calc, 0), u"Unknown function f"_s);
    }

    void previewChangesNothing()
    {
        Calculator calc;
        QCOMPARE(calc.preview(u"x = 5"_s), u"5"_s);
        QVERIFY(!calc.isVariable(u"x"_s));
        QCOMPARE(calc.preview(u"1 +"_s), QString());
        QCOMPARE(calc.preview(u"f(x) = x"_s), QString());
        QCOMPARE(calc.history()->count(), 0);
        QCOMPARE(calc.ans(), u"0"_s);
    }

    void variablesListed()
    {
        Calculator calc;
        calc.evaluate(u"beta = 2"_s);
        calc.evaluate(u"alpha = 1"_s);
        NameListModel *variables = calc.variables();
        // ans, pi and e first, then the user's in alphabetical order.
        QCOMPARE(variables->count(), 5);
        QCOMPARE(variables->nameAt(0), u"ans"_s);
        QCOMPARE(variables->nameAt(3), u"alpha"_s);
        QCOMPARE(variables->nameAt(4), u"beta"_s);
        QVERIFY(variables->data(variables->index(1), NameListModel::BuiltinRole).toBool());
        variables->setFilter(u"al"_s);
        QCOMPARE(variables->count(), 1);
        variables->setFilter({});
        // Bound by entries, which say so; they can be edited and removed
        // like the others.
        QCOMPARE(variables->data(variables->index(3), NameListModel::DescriptionRole).toString(),
                 u"Defined by $2"_s);
        QVERIFY(!variables->data(variables->index(3), NameListModel::BuiltinRole).toBool());
        QCOMPARE(variables->data(variables->index(3), NameListModel::EditTextRole).toString(), u"1"_s);
        // Removing one keeps its entry, without the assignment.
        calc.removeVariable(u"alpha"_s);
        QCOMPARE(variables->count(), 4);
        QCOMPARE(calc.history()->expressionAt(1), u"1"_s);
        QCOMPARE(calc.history()->count(), 2);
        // Variables a script set are the environment's own.
        QVERIFY(calc.script()->run(u"calc.set('delta', 3)"_s));
        QCOMPARE(variables->count(), 5);
        QCOMPARE(variables->data(variables->index(4), NameListModel::EditTextRole).toString(), u"3"_s);
        calc.clearVariables();
        QCOMPARE(variables->count(), 3);
        QCOMPARE(calc.history()->expressionAt(0), u"2"_s);
    }

    void variablesAreEditable()
    {
        Calculator calc;
        calc.evaluate(u"a = 2"_s);
        calc.evaluate(u"b = a * 3"_s);
        calc.evaluate(u"b + 1"_s);
        // A bound one changes its entry, and what depends on it follows.
        QCOMPARE(calc.setVariable(u"a"_s, u"5"_s), QString());
        QCOMPARE(calc.history()->expressionAt(0), u"a = 5"_s);
        QCOMPARE(resultAt(calc, 2), u"16"_s);
        QCOMPARE(calc.variables()->data(calc.variables()->index(4), NameListModel::EditTextRole).toString(),
                 u"a * 3"_s);
        // A change that does not work changes nothing.
        QCOMPARE(calc.setVariable(u"a"_s, u"1 +"_s), u"Expression is incomplete"_s);
        QCOMPARE(calc.setVariable(u"b"_s, u"zz * 2"_s), u"Unknown variable zz"_s);
        QCOMPARE(calc.history()->expressionAt(0), u"a = 5"_s);
        QCOMPARE(calc.history()->expressionAt(1), u"b = a * 3"_s);
        QCOMPARE(resultAt(calc, 2), u"16"_s);
        QCOMPARE(calc.setVariable(u"a"_s, u" "_s), u"Expected a value"_s);
        // Without lighting up the entries depending on it.
        QCOMPARE(roleAt(calc, 2, HistoryModel::RevisionRole).toInt(), 1);
        // A loop only shows once bound, and is taken back.
        QCOMPARE(calc.setVariable(u"a"_s, u"b"_s), u"Binding loop: a \u2192 b \u2192 a"_s);
        QCOMPARE(calc.history()->expressionAt(0), u"a = 5"_s);
        QCOMPARE(resultAt(calc, 2), u"16"_s);
        // One of several names an entry assigns moves to a new entry.
        calc.evaluate(u"p = q = 2"_s);
        QCOMPARE(calc.setVariable(u"q"_s, u"7"_s), QString());
        QCOMPARE(calc.history()->expressionAt(3), u"p = 2"_s);
        QCOMPARE(calc.history()->expressionAt(4), u"q = 7"_s);
        QVERIFY(calc.evaluate(u"p * q"_s));
        QCOMPARE(calc.ans(), u"14"_s);
        // One the environment holds takes the expression's value now.
        QVERIFY(calc.script()->run(u"calc.set('w', 3)"_s));
        QCOMPARE(calc.setVariable(u"w"_s, u"a + 1"_s), QString());
        QVERIFY(calc.evaluate(u"w"_s));
        QCOMPARE(calc.ans(), u"6"_s);
        // Built-in names, results and functions are not variables to edit.
        QCOMPARE(calc.setVariable(u"pi"_s, u"3"_s), u"pi cannot be changed"_s);
        QCOMPARE(calc.setVariable(u"ans"_s, u"3"_s), u"ans cannot be changed"_s);
        QCOMPARE(calc.setVariable(u"$1"_s, u"3"_s), u"$1 cannot be changed"_s);
        calc.evaluate(u"f(x) = x"_s);
        QCOMPARE(calc.setVariable(u"f"_s, u"3"_s), u"f is a function"_s);
        // Removing a variable takes it out of every entry assigning it,
        // and those using it get its last value.
        calc.evaluate(u"x = 1"_s);
        calc.evaluate(u"x = 2"_s);
        calc.evaluate(u"y = x"_s);
        const int rows = calc.history()->count();
        calc.removeVariable(u"x"_s);
        QCOMPARE(calc.history()->expressionAt(rows - 3), u"1"_s);
        QCOMPARE(calc.history()->expressionAt(rows - 2), u"2"_s);
        QCOMPARE(calc.history()->expressionAt(rows - 1), u"y = 2"_s);
    }

    void removedVariablesLeaveTheirValue()
    {
        Calculator calc;
        QSignalSpy removed(&calc, &Calculator::variableRemoved);
        calc.evaluate(u"a = 5"_s);
        calc.evaluate(u"b = a * 2"_s);
        calc.evaluate(u"c = 2a"_s);
        calc.evaluate(u"d = a^2 + a(1)"_s);
        calc.evaluate(u"f(t) = t + a"_s);
        calc.evaluate(u"f(1)"_s);
        calc.evaluate(u"g(a) = a + 1"_s);
        // Counted where they are used: entries, functions and curves.
        NameListModel *variables = calc.variables();
        auto references = [variables](const QString &name) {
            for (int row = 0; row < variables->count(); ++row) {
                if (variables->nameAt(row) == name)
                    return variables->data(variables->index(row), NameListModel::ReferencesRole).toInt();
            }
            return -1;
        };
        QCOMPARE(references(u"a"_s), 4);
        QCOMPARE(references(u"b"_s), 0);
        calc.setCurveExpressions({u"a sin(x)"_s, u"x"_s});
        QCOMPARE(references(u"a"_s), 5);
        QCOMPARE(variables->data(variables->index(3), NameListModel::DescriptionRole).toString(),
                 u"Defined by $1, used in 5 places"_s);

        calc.removeVariable(u"a"_s);
        QCOMPARE(calc.history()->expressionAt(0), u"5"_s);
        QCOMPARE(calc.history()->expressionAt(1), u"b = 5 * 2"_s);
        QCOMPARE(calc.history()->expressionAt(2), u"c = 2(5)"_s);
        QCOMPARE(calc.history()->expressionAt(3), u"d = 5^2 + (5)(1)"_s);
        QCOMPARE(calc.history()->expressionAt(4), u"f(t) = t + 5"_s);
        // A parameter of the same name is not the variable.
        QCOMPARE(calc.history()->expressionAt(6), u"g(a) = a + 1"_s);
        QCOMPARE(resultAt(calc, 1), u"10"_s);
        QCOMPARE(resultAt(calc, 2), u"10"_s);
        QCOMPARE(resultAt(calc, 3), u"30"_s);
        QCOMPARE(resultAt(calc, 5), u"6"_s);
        QCOMPARE(removed.count(), 1);
        QCOMPARE(removed[0][0].toString(), u"a"_s);
        QCOMPARE(removed[0][1].toString(), u"5"_s);
        QCOMPARE(calc.replaceInCurve(u"a sin(x)"_s, u"a"_s, u"5"_s), u"(5) sin(x)"_s);
        QCOMPARE(calc.replaceInCurve(u"sin(a) + (a)"_s, u"a"_s, u"5"_s), u"sin(5) + (5)"_s);
        // A curve's x is what it is plotted over, never the variable x.
        QCOMPARE(calc.replaceInCurve(u"sin(x)"_s, u"x"_s, u"5"_s), u"sin(x)"_s);

        // Negative numbers keep to themselves, other numbers stay exact.
        calc.evaluate(u"n = -3"_s);
        calc.evaluate(u"m = n^2"_s);
        calc.removeVariable(u"n"_s);
        QCOMPARE(calc.history()->expressionAt(8), u"m = (-3)^2"_s);
        QCOMPARE(resultAt(calc, 8), u"9"_s);
        QVERIFY(calc.script()->run(u"calc.set('w', 0.1)"_s));
        calc.evaluate(u"k = w * 10"_s);
        calc.removeVariable(u"w"_s);
        QCOMPARE(calc.history()->expressionAt(9), u"k = 0.1 * 10"_s);
        // One without a value leaves its references to say so.
        calc.evaluate(u"z = 1 / 0"_s);
        calc.evaluate(u"z + 1"_s);
        calc.removeVariable(u"z"_s);
        QCOMPARE(errorAt(calc, 11), u"Unknown variable z"_s);
        // Wiping them all does the same for each.
        calc.evaluate(u"p = 2"_s);
        calc.evaluate(u"q = p + 1"_s);
        calc.evaluate(u"p q"_s);
        calc.clearVariables();
        QCOMPARE(calc.history()->expressionAt(13), u"2 + 1"_s);
        QCOMPARE(calc.history()->expressionAt(14), u"(2) (3)"_s);
        QCOMPARE(resultAt(calc, 14), u"6"_s);
    }

    void variablesAreCheckedAndRenamed()
    {
        Calculator calc;
        QSignalSpy renamed(&calc, &Calculator::variableRenamed);
        calc.evaluate(u"a = 5"_s);
        calc.evaluate(u"b = a * 2"_s);
        calc.evaluate(u"f(t) = t + a"_s);
        calc.evaluate(u"g(a) = a + 1"_s);
        calc.evaluate(u"h(z) = z + a"_s);
        calc.setCurveExpressions({u"a x"_s});
        // What is wrong, without changing anything.
        QCOMPARE(calc.checkVariable(u"c = 1"_s), QString());
        QCOMPARE(calc.checkVariable(u"c"_s), u"Expected a name, = and its value"_s);
        QCOMPARE(calc.checkVariable(u"c ="_s), u"Expression is incomplete"_s);
        QCOMPARE(calc.checkVariable(u"b = 1"_s), u"b is a variable already"_s);
        QCOMPARE(calc.checkVariable(u"a = 7"_s, u"a"_s), QString());
        QCOMPARE(calc.checkVariable(u"a = a + 1"_s, u"a"_s), u"a depends on itself"_s);
        QCOMPARE(calc.checkVariable(u"b = 1"_s, u"a"_s), u"b is a variable already"_s);
        QCOMPARE(calc.checkVariable(u"c = a + 1"_s, u"a"_s), u"a is the name being changed"_s);
        QCOMPARE(calc.checkVariable(u"z = 1"_s, u"a"_s), u"z is a parameter of h"_s);
        QCOMPARE(calc.checkVariable(u"x = 1"_s, u"a"_s), u"x is what the curves are plotted over"_s);
        QCOMPARE(calc.checkVariable(u"f = 1"_s, u"a"_s), u"f is a function"_s);
        QCOMPARE(calc.history()->expressionAt(0), u"a = 5"_s);

        // A new name goes everywhere the old one was, values unchanged.
        QCOMPARE(calc.changeVariable(u"a"_s, u"c = 5"_s), QString());
        QCOMPARE(calc.history()->expressionAt(0), u"c = 5"_s);
        QCOMPARE(calc.history()->expressionAt(1), u"b = c * 2"_s);
        QCOMPARE(calc.history()->expressionAt(2), u"f(t) = t + c"_s);
        QCOMPARE(calc.history()->expressionAt(3), u"g(a) = a + 1"_s);
        QCOMPARE(calc.history()->expressionAt(4), u"h(z) = z + c"_s);
        QCOMPARE(resultAt(calc, 1), u"10"_s);
        QVERIFY(!calc.isVariable(u"a"_s));
        QCOMPARE(renamed.count(), 1);
        QCOMPARE(renamed[0][0].toString(), u"a"_s);
        QCOMPARE(renamed[0][1].toString(), u"c"_s);
        QCOMPARE(calc.renameInCurve(u"a x"_s, u"a"_s, u"c"_s), u"c x"_s);
        QCOMPARE(calc.renameInCurve(u"sin(x)"_s, u"x"_s, u"c"_s), u"sin(x)"_s);
        // A new name and a new expression at once.
        QCOMPARE(calc.changeVariable(u"c"_s, u"d = 6"_s), QString());
        QCOMPARE(calc.history()->expressionAt(0), u"d = 6"_s);
        QCOMPARE(resultAt(calc, 1), u"12"_s);
        // An unchanged text changes nothing; a bad one is refused.
        QCOMPARE(calc.changeVariable(u"d"_s, u"d = 6"_s), QString());
        QCOMPARE(calc.changeVariable(u"d"_s, u"d = 1 /"_s), u"Expression is incomplete"_s);
        QCOMPARE(calc.changeVariable(u"nothing"_s, u"e2 = 1"_s), u"nothing is not a variable"_s);
        // The environment's own are renamed too.
        QVERIFY(calc.script()->run(u"calc.set('w', 2)"_s));
        calc.evaluate(u"w * 10"_s);
        QCOMPARE(calc.changeVariable(u"w"_s, u"v = 2"_s), QString());
        QVERIFY(calc.isVariable(u"v"_s));
        QVERIFY(!calc.isVariable(u"w"_s));
        QCOMPARE(calc.history()->expressionAt(5), u"v * 10"_s);
        QCOMPARE(resultAt(calc, 5), u"20"_s);
    }

    void variablesCanBeAdded()
    {
        Calculator calc;
        QCOMPARE(calc.addVariable(u" r = 3 * 2 "_s), QString());
        QCOMPARE(calc.history()->expressionAt(0), u"r = 3 * 2"_s);
        QVERIFY(calc.isVariable(u"r"_s));
        QCOMPARE(calc.addVariable(u"r = 1"_s), u"r is a variable already"_s);
        QCOMPARE(calc.addVariable(u"pi = 1"_s), u"pi cannot be a variable"_s);
        QCOMPARE(calc.addVariable(u"sin = 1"_s), u"sin cannot be a variable"_s);
        QCOMPARE(calc.addVariable(u"3"_s), u"Expected a name, = and its value"_s);
        QCOMPARE(calc.addVariable(u"a = b = 1"_s), u"Expected a name, = and its value"_s);
        QCOMPARE(calc.addVariable(u"f(x) = x"_s), u"Expected a name, = and its value"_s);
        QCOMPARE(calc.addVariable(u"s = zz"_s), u"Unknown variable zz"_s);
        QCOMPARE(calc.addVariable(u"s ="_s), u"Expression is incomplete"_s);
        QCOMPARE(calc.history()->count(), 1);
        // Curves do not use a variable named x: theirs is the plot's.
        QCOMPARE(calc.addVariable(u"x = 2"_s), QString());
        calc.setCurveExpressions({u"sin(x)"_s, u"x r"_s});
        NameListModel *variables = calc.variables();
        for (int row = 0; row < variables->count(); ++row) {
            const int used = variables->data(variables->index(row), NameListModel::ReferencesRole).toInt();
            if (variables->nameAt(row) == u"x"_s)
                QCOMPARE(used, 0);
            if (variables->nameAt(row) == u"r"_s)
                QCOMPARE(used, 1);
        }
    }

    void editsUpdateWhatDependsOnThem()
    {
        Calculator calc;
        calc.evaluate(u"a = 3"_s);
        calc.evaluate(u"b = a * 2"_s);
        calc.evaluate(u"$2 + 1"_s);
        calc.evaluate(u"10"_s);
        QCOMPARE(resultAt(calc, 2), u"7"_s);
        QCOMPARE(roleAt(calc, 2, HistoryModel::NameRole).toString(), u"$3"_s);
        QVERIFY(calc.edit(0, u"a = 5"_s));
        QCOMPARE(resultAt(calc, 0), u"5"_s);
        QCOMPARE(resultAt(calc, 1), u"10"_s);
        QCOMPARE(resultAt(calc, 2), u"11"_s);
        // The entries that followed say so; the one edited and the one
        // that does not depend on it do not.
        QCOMPARE(roleAt(calc, 0, HistoryModel::RevisionRole).toInt(), 0);
        QCOMPARE(roleAt(calc, 1, HistoryModel::RevisionRole).toInt(), 1);
        QCOMPARE(roleAt(calc, 2, HistoryModel::RevisionRole).toInt(), 1);
        QCOMPARE(roleAt(calc, 3, HistoryModel::RevisionRole).toInt(), 0);
        // Names stay with their entries.
        QCOMPARE(roleAt(calc, 2, HistoryModel::NameRole).toString(), u"$3"_s);
        QVERIFY(!calc.edit(1, u"b = a / 0"_s));
        QCOMPARE(errorAt(calc, 1), u"Division by zero"_s);
        QCOMPARE(errorAt(calc, 2), u"$2 has an error"_s);
        QCOMPARE(roleAt(calc, 2, HistoryModel::ErrorPositionRole).toInt(), 0);
        QVERIFY(!calc.evaluate(u"$9"_s));
        QCOMPARE(errorAt(calc, 4), u"There is no $9"_s);
        QCOMPARE(calc.error(), u"There is no $9"_s);
        // The error is the edited entry's, not the last one's.
        QVERIFY(calc.edit(4, u"$4"_s));
        QCOMPARE(calc.error(), QString());
        QVERIFY(!calc.edit(0, u"a = 1 +"_s));
        QCOMPARE(calc.error(), u"Expression is incomplete"_s);
        QVERIFY(errorAt(calc, 4).isEmpty());
        calc.removeEntry(3);
        QCOMPARE(calc.error(), QString());
    }

    void latestAssignmentWins()
    {
        Calculator calc;
        calc.evaluate(u"x = 1"_s);
        calc.evaluate(u"y = x * 2"_s);
        QCOMPARE(resultAt(calc, 1), u"2"_s);
        calc.evaluate(u"x = 5"_s);
        QCOMPARE(resultAt(calc, 1), u"10"_s);
        QCOMPARE(roleAt(calc, 0, HistoryModel::ReplacedRole).toString(), u"x is redefined in $3"_s);
        QCOMPARE(roleAt(calc, 2, HistoryModel::ReplacedRole).toString(), QString());
        // Taking the later assignment back gives x to the earlier one again.
        calc.edit(2, u"z = 0"_s);
        QCOMPARE(resultAt(calc, 1), u"2"_s);
        QCOMPARE(roleAt(calc, 0, HistoryModel::ReplacedRole).toString(), QString());
        // Order does not matter: a name defined further down binds too.
        QVERIFY(!calc.evaluate(u"w = v + 1"_s));
        QCOMPARE(errorAt(calc, 3), u"Unknown variable v"_s);
        calc.evaluate(u"v = 41"_s);
        QCOMPARE(resultAt(calc, 3), u"42"_s);
        // So does a name that turns from a function into a variable.
        calc.evaluate(u"g(t) = t + 1"_s);
        calc.evaluate(u"g(1)"_s);
        QCOMPARE(resultAt(calc, 6), u"2"_s);
        calc.edit(5, u"g = 4"_s);
        QCOMPARE(resultAt(calc, 6), u"4"_s); // g times 1
    }

    void bindingLoopsAreErrors()
    {
        Calculator calc;
        QVERIFY(!calc.evaluate(u"x = x + 1"_s));
        QCOMPARE(errorAt(calc, 0), u"x depends on itself"_s);
        calc.evaluate(u"a = b + 1"_s);
        calc.evaluate(u"b = a + 1"_s);
        QCOMPARE(errorAt(calc, 1), u"Binding loop: a → b → a"_s);
        QCOMPARE(errorAt(calc, 2), u"Binding loop: a → b → a"_s);
        calc.evaluate(u"c = a * 2"_s);
        QCOMPARE(errorAt(calc, 3), u"a has an error"_s);
        calc.edit(2, u"b = 2"_s);
        QCOMPARE(resultAt(calc, 1), u"3"_s);
        QCOMPARE(resultAt(calc, 3), u"6"_s);
        // Through entry names and functions too.
        calc.evaluate(u"$7 + 1"_s);
        calc.evaluate(u"f(t) = t + $5"_s);
        calc.evaluate(u"f(1)"_s);
        QCOMPARE(errorAt(calc, 4), u"Binding loop: $5 → $7 → $5"_s);
        // Assigning inside an expression would bind behind the history's back.
        QVERIFY(!calc.evaluate(u"1 + (y = 2)"_s));
        QCOMPARE(errorAt(calc, 7), u"y can only be assigned at the start"_s);
    }

    void ansIsTheEntryAbove()
    {
        Calculator calc;
        calc.evaluate(u"2"_s);
        calc.evaluate(u"1 / 0"_s);
        calc.evaluate(u"f(x) = x"_s);
        calc.evaluate(u"ans * 3"_s);
        QCOMPARE(resultAt(calc, 3), u"6"_s);
        calc.edit(0, u"5"_s);
        QCOMPARE(resultAt(calc, 3), u"15"_s);
        calc.edit(1, u"1 / 2"_s);
        QCOMPARE(resultAt(calc, 3), u"1.5"_s);
        QCOMPARE(calc.ans(), u"1.5"_s);
    }

    void unchangedEntriesKeepTheirValues()
    {
        Calculator calc;
        calc.evaluate(u"r = random()"_s);
        calc.evaluate(u"s = 1"_s);
        calc.evaluate(u"r + s"_s);
        const double r = roleAt(calc, 0, HistoryModel::ValueRole).toDouble();
        calc.edit(1, u"s = 2"_s);
        QCOMPARE(roleAt(calc, 0, HistoryModel::ValueRole).toDouble(), r);
        QCOMPARE(roleAt(calc, 2, HistoryModel::ValueRole).toDouble(), r + 2);
        calc.evaluate(u"1 + 1"_s);
        QCOMPARE(roleAt(calc, 0, HistoryModel::ValueRole).toDouble(), r);
    }

    void functionsBindToo()
    {
        Calculator calc;
        calc.evaluate(u"k = 2"_s);
        calc.evaluate(u"f(x) = x * k"_s);
        calc.evaluate(u"f(3)"_s);
        QCOMPARE(resultAt(calc, 2), u"6"_s);
        calc.edit(0, u"k = 10"_s);
        QCOMPARE(resultAt(calc, 2), u"30"_s);
        calc.edit(1, u"f(x) = x + k"_s);
        QCOMPARE(resultAt(calc, 2), u"13"_s);
        // A parameter never reaches an entry the body reads.
        calc.evaluate(u"m = x"_s);
        calc.evaluate(u"h(x) = m"_s);
        QVERIFY(!calc.evaluate(u"h(1)"_s));
        QCOMPARE(errorAt(calc, 5), u"m has an error"_s);
        QCOMPARE(errorAt(calc, 3), u"Unknown variable x"_s);
        // Entries with angles follow the unit.
        calc.evaluate(u"sin(pi / 2)"_s);
        QCOMPARE(resultAt(calc, 6), u"1"_s);
        calc.setAngleUnit(Calculator::Degrees);
        QCOMPARE(resultAt(calc, 6), u"0.027412133592044293517788488196452604501785152527218"_s);
    }

    void clearingTheHistoryKeepsWhatItDefined()
    {
        Calculator calc;
        calc.evaluate(u"x = 3"_s);
        calc.evaluate(u"f(a) = a * x"_s);
        calc.evaluate(u"7"_s);
        calc.clearHistory();
        QCOMPARE(calc.history()->count(), 0);
        QVERIFY(calc.isVariable(u"x"_s));
        QCOMPARE(calc.ans(), u"7"_s);
        QVERIFY(calc.evaluate(u"f(2)"_s));
        QCOMPARE(calc.ans(), u"6"_s);
        // Plain values again, which the list can remove.
        calc.removeUserFunction(u"f"_s);
        QVERIFY(!calc.evaluate(u"f(2)"_s));
        QCOMPARE(roleAt(calc, 0, HistoryModel::NameRole).toString(), u"$1"_s);
    }

    void formatsFollowSettings()
    {
        Calculator calc;
        calc.evaluate(u"10 / 4"_s);
        calc.evaluate(u"255"_s);
        calc.setResultFormat(Calculator::Hexadecimal);
        QCOMPARE(calc.history()->resultAt(1), u"0xff"_s);
        QCOMPARE(calc.history()->resultAt(0), u"0x2.8"_s);
        calc.setResultFormat(Calculator::Fixed);
        calc.setPrecision(3);
        QCOMPARE(calc.history()->resultAt(0), u"2.500"_s);
        QCOMPARE(calc.ans(), u"255.000"_s);
        calc.setAngleUnit(Calculator::Degrees);
        calc.setResultFormat(Calculator::General);
        calc.setPrecision(-1);
        calc.evaluate(u"cos(60)"_s);
        QCOMPARE(calc.ans(), u"0.5"_s);
    }

    void completions()
    {
        Calculator calc;
        calc.evaluate(u"sigma = 3"_s);
        const QVariantList list = calc.completions(u"si"_s);
        QStringList texts;
        for (const QVariant &item : list)
            texts.append(item.toMap().value(u"text"_s).toString());
        QCOMPARE(texts, (QStringList{u"sigma"_s, u"sign(x)"_s, u"simplify(\"expression\")"_s, u"sin(x)"_s, u"sinh(x)"_s, u"size(A [, dim])"_s}));
        QCOMPARE(list[3].toMap().value(u"insert"_s).toString(), u"sin("_s);
    }

    void sessionRoundTrip()
    {
        Calculator calc;
        calc.evaluate(u"x = 1.5"_s);
        calc.evaluate(u"f(a) = a + x"_s);
        calc.evaluate(u"f(1)"_s);
        calc.evaluate(u"1 / 0"_s);
        const QString json = calc.sessionJson();

        Calculator other;
        QVERIFY(other.loadSessionJson(json));
        QCOMPARE(other.history()->count(), 4);
        QCOMPARE(other.history()->resultAt(1), u"f(a) = a + x"_s);
        QCOMPARE(other.history()->resultAt(2), u"2.5"_s);
        QCOMPARE(other.history()->data(other.history()->index(3), HistoryModel::ErrorRole).toString(),
                 u"Division by zero"_s);
        QVERIFY(other.evaluate(u"f(2)"_s));
        QCOMPARE(other.ans(), u"3.5"_s);
        // Still bound after loading, under the same names.
        QCOMPARE(roleAt(other, 4, HistoryModel::NameRole).toString(), u"$5"_s);
        other.edit(0, u"x = 10"_s);
        QCOMPARE(resultAt(other, 2), u"11"_s);
        QCOMPARE(resultAt(other, 4), u"12"_s);
        // Version 1 sessions saved the bound names as plain ones too.
        Calculator old;
        QVERIFY(old.loadSessionJson(uR"({"version": 1, "variables": {"x": 1.5, "ans": 2.5},
            "history": [{"expression": "x = 1.5", "value": 1.5}, {"expression": "x * 2", "value": 3}]})"_s));
        QCOMPARE(old.variables()->count(), 4);
        old.edit(0, u"x = 4"_s);
        QCOMPARE(resultAt(old, 1), u"8"_s);

        QTemporaryDir dir;
        const QUrl file = QUrl::fromLocalFile(dir.filePath(u"session.json"_s));
        QVERIFY(calc.saveSession(file));
        QCOMPARE(calc.sessionFile(), file.toLocalFile());
        Calculator third;
        QVERIFY(third.loadSession(file));
        QCOMPARE(third.variables()->count(), 4);
        third.newSession();
        QCOMPARE(third.history()->count(), 0);
        QCOMPARE(third.variables()->count(), 3);
        QCOMPARE(third.sessionFile(), QString());
        QVERIFY(!third.loadSession(QUrl::fromLocalFile(dir.filePath(u"missing.json"_s))));
    }

    void scriptsSeeTheCalculator()
    {
        Calculator calc;
        ScriptEngine *script = calc.script();
        calc.evaluate(u"x = 4"_s);
        QVERIFY(script->run(u"print(calc.eval('x * 2'), calc.get('x'), calc.ans)"_s));
        QCOMPARE(script->output(), u"8 4 4\n"_s);
        script->clearOutput();
        QVERIFY(script->run(u"calc.set('y', 7); calc.run('y + 1')"_s));
        QCOMPARE(calc.ans(), u"8"_s);
        QCOMPARE(calc.history()->count(), 2);
        // A calculator error is a JavaScript error with its message.
        QVERIFY(!script->run(u"calc.eval('1 / 0')"_s));
        QVERIFY(script->output().contains(u"Division by zero"_s));
        script->clearOutput();
        QVERIFY(!script->run(u"calc.set('pi', 3)"_s));
        QVERIFY(script->output().contains(u"pi is a constant"_s));
        QCOMPARE(script->run(u"calc.history().length"_s), true);
        QVERIFY(script->output().endsWith(u"2\n"_s));
        // A bound name changes through its entry only.
        script->clearOutput();
        QVERIFY(!script->run(u"calc.set('x', 3)"_s));
        QVERIFY(script->output().contains(u"x is defined by $1"_s));
    }

    void scriptsTakePartInBindings()
    {
        Calculator calc;
        ScriptEngine *script = calc.script();
        // What a script function reads is a dependency like any other.
        QVERIFY(script->run(u"calc.define('twice', () => 2 * calc.get('k'), 0)"_s));
        calc.evaluate(u"k = 2"_s);
        calc.evaluate(u"twice()"_s);
        QCOMPARE(resultAt(calc, 1), u"4"_s);
        calc.edit(0, u"k = 5"_s);
        QCOMPARE(resultAt(calc, 1), u"10"_s);
        // Defining a function a script uses updates the entries using it.
        QVERIFY(!calc.evaluate(u"later(1)"_s));
        QVERIFY(script->run(u"calc.define('later', x => x + 1)"_s));
        QCOMPARE(resultAt(calc, 2), u"2"_s);
        // And so does a variable a script sets.
        QVERIFY(!calc.evaluate(u"p * 2"_s));
        QVERIFY(script->run(u"calc.set('p', 4)"_s));
        QCOMPARE(resultAt(calc, 3), u"8"_s);
        QVERIFY(script->run(u"calc.eval('p = 5')"_s));
        QCOMPARE(resultAt(calc, 3), u"10"_s);
        // A script function the history calls cannot change it meanwhile.
        QVERIFY(script->run(u"calc.define('meddle', () => { calc.set('q', 1); return 1 }, 0)"_s));
        QVERIFY(!calc.evaluate(u"meddle()"_s));
        QVERIFY(errorAt(calc, 4).contains(u"cannot change anything while the history updates"_s));
        QVERIFY(!script->run(u"calc.define('k', x => x)"_s));
        QVERIFY(script->output().contains(u"k is defined by $1"_s));
    }

    void scriptsDefineFunctions()
    {
        Calculator calc;
        ScriptEngine *script = calc.script();
        QVERIFY(script->run(u"calc.define('cube', x => x * x * x); calc.define('sumsq', (...a) => a.reduce((s, v) => s + v * v, 0))"_s));
        QVERIFY(calc.evaluate(u"cube(3)"_s));
        QCOMPARE(calc.ans(), u"27"_s);
        QVERIFY(calc.evaluate(u"sumsq(1, 2, 3)"_s));
        QCOMPARE(calc.ans(), u"14"_s);
        QVERIFY(!calc.evaluate(u"cube(1, 2)"_s));
        QCOMPARE(calc.history()->data(calc.history()->index(2), HistoryModel::ErrorRole).toString(),
                 u"cube takes one argument"_s);
        // Listed with the functions, and gone when undefined.
        bool listed = false;
        for (int row = 0; row < calc.functions()->count(); ++row)
            listed = listed || calc.functions()->nameAt(row) == u"cube"_s;
        QVERIFY(listed);
        QVERIFY(!script->run(u"calc.define('sin', x => x)"_s));
        QVERIFY(!script->run(u"calc.define('bad', 3)"_s));
        QVERIFY(script->run(u"calc.define('fails', x => { throw new Error('nope') })"_s));
        QVERIFY(!calc.evaluate(u"fails(1)"_s));
        QVERIFY(calc.history()->data(calc.history()->index(3), HistoryModel::ErrorRole).toString().contains(u"nope"_s));
        QVERIFY(script->run(u"calc.undefine('cube')"_s));
        QVERIFY(!calc.evaluate(u"cube(2)"_s));
    }

    void scriptsPlot()
    {
        Calculator calc;
        ScriptEngine *script = calc.script();
        Figure *figure = script->figure();
        // The current axes, which plotting makes when there are none.
        auto ax = [figure] { return figure->current(); };
        QSignalSpy changed(figure, &Figure::changed);
        QVERIFY(script->run(u"calc.plot('sin(x)', 'red'); calc.plot('x^2')"_s));
        QVERIFY(changed.count() > 0);
        QCOMPARE(ax()->count(), 2);
        QCOMPARE(ax()->series()[0].expression, u"sin(x)"_s);
        QCOMPARE(ax()->series()[0].color, u"red"_s);
        QCOMPARE(ax()->series()[1].color, QString());
        // calc.plot keeps the standard view.
        QVERIFY(!ax()->fitted());
        // Each run starts with no curves, and clearPlots() takes them away.
        QVERIFY(script->run(u"calc.plot('cos(x)')"_s));
        QCOMPARE(ax()->count(), 1);
        QCOMPARE(ax()->series()[0].expression, u"cos(x)"_s);
        QVERIFY(script->run(u"calc.plot('1'); calc.clearPlots(); calc.plot('2')"_s));
        QCOMPARE(ax()->count(), 1);
        QVERIFY(script->run(u"print('no curves')"_s));
        QCOMPARE(figure->count(), 0);
    }

    void matlabPlotting()
    {
        Calculator calc;
        ScriptEngine *script = calc.script();
        Figure *figure = script->figure();
        // The current axes, which plotting makes when there are none.
        auto ax = [figure] { return figure->current(); };
        auto run = [&](const QString &code) {
            const bool ok = script->run(code);
            if (!ok)
                qWarning().noquote() << script->output();
            return ok;
        };

        // plot(y) counts x from 1; plot(x, y, spec) takes MATLAB's line specs.
        QVERIFY(run(u"plot([3, 1, 2])"_s));
        QCOMPARE(ax()->count(), 1);
        QCOMPARE(ax()->series()[0].points, (QList<QPointF>{{1, 3}, {2, 1}, {3, 2}}));
        QVERIFY(ax()->series()[0].isData);
        QVERIFY(ax()->fitted());
        QVERIFY(run(u"plot([1, 2], [3, 4], 'r--o', [1, 2], [5, 6], 'k:')"_s));
        QCOMPARE(ax()->count(), 2);
        const Axes::Series &first = ax()->series()[0];
        QCOMPARE(first.color, u"#ff0000"_s);
        QCOMPARE(first.lineStyle, u"--"_s);
        QCOMPARE(first.marker, u"o"_s);
        QCOMPARE(ax()->series()[1].color, u"#000000"_s);
        QCOMPARE(ax()->series()[1].lineStyle, u":"_s);
        // A marker alone draws no line, and a spec without color keeps the palette's.
        QVERIFY(run(u"plot([1, 2], [3, 4], 'x')"_s));
        QCOMPARE(ax()->series()[0].lineStyle, u"none"_s);
        QCOMPARE(ax()->series()[0].color, QString());
        // Name-value pairs apply to every series of the call.
        QVERIFY(run(u"plot([1, 2], [[1, 2], [3, 4]], 'LineWidth', 3, 'Color', [0, 0.5, 1], "
                    "'Marker', 'square', 'MarkerFaceColor', 'g', 'DisplayName', 'rows')"_s));
        QCOMPARE(ax()->count(), 2);
        for (const Axes::Series &series : ax()->series()) {
            QCOMPARE(series.lineWidth, 3.0);
            QCOMPARE(series.color, u"#0080ff"_s);
            QCOMPARE(series.marker, u"s"_s);
            QCOMPARE(series.markerFace, u"#00ff00"_s);
            QCOMPARE(series.label, u"rows"_s);
        }
        QCOMPARE(ax()->series()[1].points[1], QPointF(2, 4));
        // Typed arrays, and null for a gap.
        QVERIFY(run(u"plot(new Float64Array([1, 2, 3]), [1, null, 3])"_s));
        QVERIFY(num::isnan(ax()->series()[0].points[1].y()));

        // Without hold each plot replaces the last, with it they add up.
        QVERIFY(run(u"title('t'); plot([1, 2]); plot([3, 4])"_s));
        QCOMPARE(ax()->count(), 1);
        QCOMPARE(ax()->title(), QString());
        QVERIFY(run(u"plot([1, 2]); hold('on'); plot([3, 4]); title(['a', 'b'])"_s));
        QCOMPARE(ax()->count(), 2);
        QVERIFY(ax()->hold());
        QCOMPARE(ax()->title(), u"a\nb"_s);
        QVERIFY(run(u"hold(true); plot([1]); hold(); plot([2])"_s));
        QCOMPARE(ax()->count(), 1);
        QVERIFY(!ax()->hold());

        // Labels, legend, grid, scales and limits.
        QVERIFY(run(u"plot([1, 2]); hold('on'); fplot('sin(x)', [0, 3], '--'); "
                    "xlabel('time'); ylabel('value'); legend('line', 'wave'); grid('off'); "
                    "axis([0, 4, -1, Infinity]); axis('equal')"_s));
        QCOMPARE(ax()->xLabel(), u"time"_s);
        QCOMPARE(ax()->yLabel(), u"value"_s);
        QVERIFY(ax()->legend());
        QCOMPARE(ax()->labelOf(0), u"line"_s);
        QCOMPARE(ax()->labelOf(1), u"wave"_s);
        QCOMPARE(ax()->grid(), 0);
        QCOMPARE(ax()->series()[1].expression, u"sin(x)"_s);
        QCOMPARE(ax()->series()[1].from, 0.0);
        QCOMPARE(ax()->series()[1].to, 3.0);
        QCOMPARE(ax()->series()[1].lineStyle, u"--"_s);
        QCOMPARE(ax()->limits()[0], 0.0);
        QCOMPARE(ax()->limits()[2], -1.0);
        QVERIFY(num::isnan(ax()->limits()[3]));
        QVERIFY(ax()->equal());
        QVERIFY(run(u"plot([1, 2]); legend(); xlim([1, 5]); ylim('auto')"_s));
        QCOMPARE(ax()->labelOf(0), u"data1"_s);
        QCOMPARE(ax()->limits()[1], 5.0);
        QVERIFY(run(u"semilogy([1, 10, 100])"_s));
        QVERIFY(ax()->yLog());
        QVERIFY(!ax()->xLog());
        QVERIFY(run(u"loglog([1, 10], [1, 10]); hold('on'); plot([1, 2])"_s));
        QVERIFY(ax()->xLog() && ax()->yLog());
        QVERIFY(run(u"plot([1, 2]); figure()"_s));
        QCOMPARE(figure->count(), 0);

        // fplot samples a JavaScript function over its interval, -5 to 5 by default.
        QVERIFY(run(u"fplot(x => x * x)"_s));
        QVERIFY(ax()->series()[0].isData);
        QCOMPARE(ax()->series()[0].points.first(), QPointF(-5, 25));
        QCOMPARE(ax()->series()[0].points.last(), QPointF(5, 25));
        QVERIFY(run(u"fplot([x => 1, 'cos(x)'], [0, 1])"_s));
        QCOMPARE(ax()->count(), 2);
        QCOMPARE(ax()->series()[0].points.last(), QPointF(1, 1));

        // linspace and logspace as in MATLAB.
        QVERIFY(run(u"print(linspace(0, 1, 5).join(' ')); print(linspace(0, 1).length); "
                    "print(logspace(0, 2, 3).join(' '))"_s));
        QVERIFY(script->output().contains(u"0 0.25 0.5 0.75 1\n100\n1 10 100\n"_s));

        // The README's example.
        QVERIFY(run(uR"(const t = linspace(0, 2 * Math.PI, 100)
plot(t, t.map(Math.sin), "b-", t, t.map(Math.cos), "r--o")
hold("on")
fplot("x / 4", [0, 6], ":")
title("sin and cos"); xlabel("t"); ylabel("value")
legend("sin", "cos", "x / 4"); grid("on"))"_s));
        QCOMPARE(ax()->count(), 3);
        QCOMPARE(ax()->labelOf(2), u"x / 4"_s);
        QCOMPARE(ax()->series()[1].marker, u"o"_s);
        QCOMPARE(ax()->grid(), 1);
        // fplot labels a function with its name, if it has one.
        QVERIFY(run(u"const square = x => x * x; fplot([square, x => x])"_s));
        QCOMPARE(ax()->labelOf(0), u"square"_s);
        QCOMPARE(ax()->labelOf(1), u"data2"_s);

        // What is wrong says so, at the line of the script that called it.
        script->clearOutput();
        QVERIFY(!script->run(u"plot([1, 2])\nplot([1, 2], [1, 2, 3])"_s));
        QVERIFY2(script->output().contains(u"Error on line 2: Error: x has 2 values and y 3"_s),
                 qPrintable(script->output()));
        // A failed plot leaves the figure as it was.
        QCOMPARE(ax()->count(), 1);
        QCOMPARE(ax()->series()[0].points.size(), 2);
        script->clearOutput();
        QVERIFY(!script->run(u"plot([1, 2], 'rq')"_s));
        QVERIFY(script->output().contains(u"rq is not a line spec or an option"_s));
        QVERIFY(!script->run(u"plot()"_s));
        QVERIFY(!script->run(u"plot(['a'])"_s));
        QVERIFY(!script->run(u"plot([1], 'Color', 'nocolor')"_s));
        QVERIFY(!script->run(u"axis([1, 0, 0, 1])"_s));
        QVERIFY(!script->run(u"axis('square')"_s));
        QVERIFY(!script->run(u"fplot(x => { throw 'no' })"_s));
        QVERIFY(!script->run(u"hold('maybe')"_s));
    }

    void moreOfMatlabsPlots()
    {
        Calculator calc;
        ScriptEngine *script = calc.script();
        Figure *figure = script->figure();
        auto ax = [figure] { return figure->current(); };
        auto run = [&](const QString &code) {
            const bool ok = script->run(code);
            if (!ok)
                qWarning().noquote() << script->output();
            return ok;
        };
        auto fails = [&](const QString &code) {
            script->clearOutput();
            return !script->run(code) && script->output().contains(u"Error"_s);
        };
        using Kind = Axes::Kind;

        // scatter: sizes are areas in square points, colors one or a value per point.
        QVERIFY(run(u"scatter([1, 2, 3], [4, 5, 6])"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Scatter);
        QCOMPARE(ax()->series()[0].marker, u"o"_s);
        QCOMPARE(ax()->series()[0].lineStyle, u"none"_s);
        QVERIFY(run(u"scatter([1, 2], [3, 4], 100, 'r', 'filled')"_s));
        QCOMPARE(ax()->series()[0].markerSize, 10.0);
        QCOMPARE(ax()->series()[0].color, u"#ff0000"_s);
        QCOMPARE(ax()->series()[0].markerFace, u"fill"_s);
        QVERIFY(run(u"scatter([1, 2, 3], [1, 2, 3], [4, 9, 16], [10, 20, 30], 'd')"_s));
        QCOMPARE(ax()->series()[0].sizes, (QList<double>{2, 3, 4}));
        QCOMPARE(ax()->series()[0].colorValues, (QList<double>{10, 20, 30}));
        QCOMPARE(ax()->series()[0].marker, u"d"_s);
        QVERIFY(run(u"scatter([1, 2], [1, 2], [], [0, 0.5, 1])"_s));
        QCOMPARE(ax()->series()[0].color, u"#0080ff"_s);
        QVERIFY(fails(u"scatter([1, 2], [1])"_s));
        QVERIFY(fails(u"scatter([1, 2], [1, 2], [1, 2, 3])"_s));

        // bar: rows of y are groups, side by side or stacked; barh lies down.
        QVERIFY(run(u"bar([3, 5])"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Bar);
        QCOMPARE(ax()->series()[0].bars, (QList<QRectF>{QRectF(0.6, 0, 0.8, 3), QRectF(1.6, 0, 0.8, 5)}));
        QVERIFY(run(u"bar([[1, 2], [3, 4]])"_s));
        QCOMPARE(ax()->count(), 2);
        QCOMPARE(ax()->series()[0].bars[0], QRectF(0.6, 0, 0.4, 1));
        QCOMPARE(ax()->series()[1].bars[0], QRectF(1.0, 0, 0.4, 2));
        QVERIFY(run(u"bar([[1, 2], [3, 4]], 'stacked')"_s));
        QCOMPARE(ax()->series()[1].bars[1], QRectF(1.6, 3, 0.8, 4));
        QVERIFY(run(u"bar([10, 20], [1, -2], 0.5, 'r')"_s));
        QCOMPARE(ax()->series()[0].bars[1], QRectF(17.5, -2, 5, 2));
        QCOMPARE(ax()->series()[0].color, u"#ff0000"_s);
        QVERIFY(run(u"barh([2], 'FaceColor', 'g', 'EdgeColor', 'none', 'FaceAlpha', 0.5)"_s));
        QCOMPARE(ax()->series()[0].bars[0], QRectF(0, 0.6, 2, 0.8));
        QCOMPARE(ax()->series()[0].edgeColor, u"none"_s);
        QCOMPARE(ax()->series()[0].faceAlpha, 0.5);
        QVERIFY(fails(u"bar([[1, 2], [3]])"_s));
        QVERIFY(fails(u"bar([1, 1], [2, 3])"_s));

        // histogram counts into bins, with MATLAB's normalizations, and says what it counted.
        QVERIFY(run(u"const h = histogram([1, 2, 2, 3, 3, 3], [0.5, 1.5, 2.5, 3.5]); "
                    "print(h.Values.join(' '), '|', h.BinEdges.join(' '), '|', h.NumBins)"_s));
        QVERIFY2(script->output().contains(u"1 2 3 | 0.5 1.5 2.5 3.5 | 3"_s), qPrintable(script->output()));
        QCOMPARE(ax()->series()[0].bars[2], QRectF(2.5, 0, 1, 3));
        QCOMPARE(ax()->series()[0].faceAlpha, 0.6);
        script->clearOutput();
        QVERIFY(run(u"print(histogram([1, 2, 3, 4], 2, 'Normalization', 'probability').Values.join(' '))"_s));
        QVERIFY(script->output().contains(u"0.5 0.5"_s));
        script->clearOutput();
        QVERIFY(run(u"const v = histogram(linspace(0, 1, 100)).Values; print(v.reduce((a, b) => a + b), v.length > 2)"_s));
        QVERIFY2(script->output().contains(u"100 true"_s), qPrintable(script->output()));
        script->clearOutput();
        QVERIFY(run(u"print(histogram([1, 1, 4], 'BinWidth', 1, 'Normalization', 'cdf').Values.join(' '))"_s));
        QVERIFY2(script->output().contains(u"0.666666666666666"_s), qPrintable(script->output()));
        // Few whole numbers: a bin for each, as MATLAB has them.
        script->clearOutput();
        QVERIFY(run(u"print(histogram([1, 2, 2, 3, 3, 3]).BinEdges.join(' '))"_s));
        QVERIFY2(script->output().contains(u"0.5 1.5 2.5 3.5"_s), qPrintable(script->output()));
        QVERIFY(fails(u"histogram([1, 2], 'Normalization', 'odd')"_s));
        QVERIFY(fails(u"histogram([1, 2], [3, 1])"_s));

        // stem, stairs and area.
        QVERIFY(run(u"stem([1, 2], 'filled')"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Stem);
        QCOMPARE(ax()->series()[0].marker, u"o"_s);
        QCOMPARE(ax()->series()[0].markerFace, u"fill"_s);
        QVERIFY(run(u"stem([1, 2], [3, 4], 'rx', 'BaseValue', 1)"_s));
        QCOMPARE(ax()->series()[0].lineStyle, u"-"_s);
        QCOMPARE(ax()->series()[0].marker, u"x"_s);
        QCOMPARE(ax()->series()[0].baseline, 1.0);
        QVERIFY(run(u"stairs([1, 3, 2], 'k--')"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Stairs);
        QCOMPARE(ax()->series()[0].lineStyle, u"--"_s);
        QVERIFY(run(u"area([[1, 2], [3, 4]])"_s));
        QCOMPARE(ax()->count(), 2);
        QCOMPARE(ax()->series()[0].lower, (QList<double>{0, 0}));
        QCOMPARE(ax()->series()[1].lower, (QList<double>{1, 3}));
        QCOMPARE(ax()->series()[1].points[1], QPointF(2, 7));

        // polarplot draws angle and radius where they land, on polar axes.
        QVERIFY(run(u"polarplot([0, Math.PI / 2], [1, 2])"_s));
        QVERIFY(ax()->polar());
        QCOMPARE(ax()->series()[0].points[0], QPointF(1, 0));
        QVERIFY(num::fabs(ax()->series()[0].points[1].x()) < 1e-12);
        QCOMPARE(ax()->series()[0].points[1].y(), 2.0);
        QVERIFY(run(u"polarplot([1, 1, 1, 1, 1]); rlim([0, 3])"_s));
        QCOMPARE(ax()->rLimit(), 3.0);
        QVERIFY(num::fabs(ax()->series()[0].points[4].x() - 1) < 1e-12);
        QVERIFY(fails(u"polarplot([1]); hold('on'); plot([1, 2])"_s));
        QVERIFY(fails(u"rlim([1, 3])"_s));
        QVERIFY(run(u"polarplot([1]); plot([1, 2])"_s));
        QVERIFY(!ax()->polar());

        // subplot: axes in a grid, each with its own series, titles and hold.
        QVERIFY(run(u"subplot(2, 1, 1); plot([1]); title('top'); hold('on'); "
                    "subplot(2, 1, 2); bar([1]); sgtitle('both')"_s));
        QCOMPARE(figure->count(), 2);
        QCOMPARE(figure->title(), u"both"_s);
        QCOMPARE(figure->axes()[0]->cell(), QRectF(0, 0, 1, 0.5));
        QCOMPARE(figure->axes()[1]->cell(), QRectF(0, 0.5, 1, 0.5));
        QCOMPARE(figure->axes()[0]->title(), u"top"_s);
        QVERIFY(figure->axes()[0]->hold());
        QVERIFY(!figure->axes()[1]->hold());
        QCOMPARE(figure->axes()[1]->series()[0].kind, Kind::Bar);
        QVERIFY(run(u"subplot(2, 1, 1); plot([1]); subplot(2, 1, 1); plot([2])"_s));
        QCOMPARE(figure->count(), 1);
        QCOMPARE(ax()->count(), 1);
        // New axes take the place of those they cover.
        QVERIFY(run(u"subplot(2, 2, 1); plot([1]); subplot(2, 2, 4); plot([1]); subplot(2, 2, [1, 2])"_s));
        QCOMPARE(figure->count(), 2);
        QCOMPARE(figure->axes()[1]->cell(), QRectF(0, 0, 1, 0.5));
        QVERIFY(fails(u"subplot(2, 2, 5)"_s));
        QVERIFY(fails(u"subplot(2, 2)"_s));

        // The colormap belongs to the figure.
        QVERIFY(run(u"subplot(1, 2, 1); scatter([1], [1], 36, [1]); subplot(1, 2, 2); colormap('hot')"_s));
        QCOMPARE(figure->colormap(), u"hot"_s);
        QCOMPARE(figure->axes()[0]->colormap(), u"hot"_s);
        QVERIFY(fails(u"colormap('nope')"_s));
    }

    void contoursAndImages()
    {
        Calculator calc;
        ScriptEngine *script = calc.script();
        Figure *figure = script->figure();
        auto ax = [figure] { return figure->current(); };
        auto run = [&](const QString &code) {
            script->clearOutput();
            const bool ok = script->run(code);
            if (!ok)
                qWarning().noquote() << script->output();
            return ok;
        };
        auto fails = [&](const QString &code) {
            script->clearOutput();
            return !script->run(code) && script->output().contains(u"Error"_s);
        };
        auto printed = [&](const QString &code) {
            run(code);
            return script->output().trimmed();
        };
        using Kind = Axes::Kind;
        auto area = [](const QPolygonF &polygon) {
            qreal sum = 0;
            for (qsizetype k = 0; k < polygon.size(); ++k) {
                const QPointF &p = polygon[k];
                const QPointF &q = polygon[(k + 1) % polygon.size()];
                sum += p.x() * q.y() - q.x() * p.y();
            }
            return num::fabs(sum) / 2;
        };

        // MATLAB's helpers for grids.
        QCOMPARE(printed(u"print(peaks(3)[1][1].toFixed(4), peaks(49).length, peaks(49)[0].length)"_s),
                 u"0.9810 49 49"_s);
        QCOMPARE(printed(u"const [X, Y] = meshgrid([1, 2, 3], [4, 5]); print(JSON.stringify(X), JSON.stringify(Y))"_s),
                 u"[[1,2,3],[1,2,3]] [[4,4,4],[5,5,5]]"_s);
        QCOMPARE(printed(u"const [X, Y] = meshgrid([-3, 3]); print(peaks(X, Y)[1][0] === peaks(2)[1][0] ? 'grid' : 'n')"_s),
                 u"grid"_s);

        // contour: the circle where a cone is 1, one closed line.
        const QString cone = u"const v = linspace(-2, 2, 21); "
                             "const Z = v.map(y => v.map(x => Math.hypot(x, y))); "_s;
        QVERIFY(run(cone + u"contour(v, v, Z, [1, 1])"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Contour);
        QCOMPARE(ax()->series()[0].lines.size(), 1);
        QCOMPARE(ax()->series()[0].lines[0].value, 1.0);
        QCOMPARE(ax()->series()[0].lines[0].shapes.size(), 1);
        const QPolygonF circle = ax()->series()[0].lines[0].shapes[0];
        QCOMPARE(circle.first(), circle.last());
        for (const QPointF &p : circle)
            QVERIFY2(num::fabs(num::hypot(p.x(), p.y()) - 1) < 0.05, qPrintable(u"%1, %2"_s.arg(p.x()).arg(p.y())));
        QVERIFY(num::fabs(area(circle) - M_PI) < 0.1);
        QVERIFY(ax()->tight());
        QCOMPARE(ax()->series()[0].extent, QRectF(-2, -2, 4, 4));
        QCOMPARE(ax()->colorMin(), 0.0);
        QCOMPARE(ax()->colorMax(), num::hypot(2.0, 2.0));
        QVERIFY(ax()->series()[0].color.isEmpty());
        // Levels: round ones by default, so many, or a step.
        QVERIFY(run(u"contour(peaks(30))"_s));
        QVERIFY(ax()->series()[0].lines.size() >= 5);
        for (const Axes::Shapes &level : ax()->series()[0].lines)
            QCOMPARE(level.value, num::round(level.value));
        QVERIFY(run(u"contour(peaks(30), 5, 'r--', 'ShowText', 'on', 'LineWidth', 2)"_s));
        QCOMPARE(ax()->series()[0].lines.size(), 5);
        QCOMPARE(ax()->series()[0].color, u"#ff0000"_s);
        QCOMPARE(ax()->series()[0].lineStyle, u"--"_s);
        QCOMPARE(ax()->series()[0].lineWidth, 2.0);
        QVERIFY(ax()->series()[0].showText);
        QVERIFY(run(u"contour(peaks(30), 'LevelStep', 2)"_s));
        for (const Axes::Shapes &level : ax()->series()[0].lines)
            QCOMPARE(num::fmod(level.value, 2.0), 0.0);

        // contourf: bands that together cover the grid, black lines.
        QVERIFY(run(cone + u"contourf(v, v, Z, [0.5, 1, 1.5])"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::ContourFill);
        QCOMPARE(ax()->series()[0].fills.size(), 4);
        QCOMPARE(ax()->series()[0].fills[0].value, 0.0);
        QCOMPARE(ax()->series()[0].fills[2].value, 1.0);
        QCOMPARE(ax()->series()[0].color, u"#000000"_s);
        qreal covered = 0;
        for (const Axes::Shapes &band : ax()->series()[0].fills) {
            for (const QPolygonF &patch : band.shapes)
                covered += area(patch);
        }
        QVERIFY2(num::fabs(covered - 16) < 1e-9, qPrintable(QString::number(covered)));
        QVERIFY(run(u"contourf(peaks(20), 'LineColor', 'none')"_s));
        QCOMPARE(ax()->series()[0].lineStyle, u"none"_s);

        // fcontour samples a function of x and y.
        QVERIFY(run(u"fcontour((x, y) => x * x + y * y, [-1, 1])"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Contour);
        QCOMPARE(ax()->series()[0].extent, QRectF(-1, -1, 2, 2));
        QVERIFY(run(u"fcontour((x, y) => x - y, 'Fill', 'on')"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::ContourFill);
        QVERIFY(fails(u"fcontour('x * y')"_s));
        QVERIFY(fails(u"fcontour((x, y) => { throw new Error('no') })"_s));
        QVERIFY(script->output().contains(u"no"_s));

        // imagesc: the first row on top, the colormap spanning the values.
        QVERIFY(run(u"imagesc([[1, 2, 3], [4, 5, 6]])"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Image);
        QCOMPARE(ax()->series()[0].columns, 3);
        QCOMPARE(ax()->series()[0].extent, QRectF(0.5, 0.5, 3, 2));
        QVERIFY(ax()->yReverse());
        QVERIFY(ax()->tight());
        QCOMPARE(printed(u"imagesc([[1, 2, 3], [4, 5, 6]]); print(clim().join(' '))"_s), u"1 6"_s);
        QVERIFY(run(u"imagesc([0, 1], [0, 10], [[1, 2, 3], [4, 5, 6]])"_s));
        QCOMPARE(ax()->series()[0].extent, QRectF(QPointF(-0.25, -5), QPointF(1.25, 15)));
        QCOMPARE(printed(u"imagesc([[1, 2]], [0, 10]); print(clim().join(' '))"_s), u"0 10"_s);
        QCOMPARE(printed(u"imagesc([[1, 2]]); clim([0, Infinity]); print(clim().join(' '))"_s), u"0 2"_s);
        // Images take no labels in the legend.
        QVERIFY(run(u"imagesc([[1]]); hold('on'); plot([1, 2]); legend('line')"_s));
        QCOMPARE(ax()->labelOf(1), u"line"_s);
        QVERIFY(!ax()->series()[0].inLegend || ax()->entries()[0].toMap().value(u"inLegend"_s) == false);
        QVERIFY(run(u"plot([1, 2]); axis('ij')"_s));
        QVERIFY(ax()->yReverse());
        QVERIFY(run(u"plot([1, 2]); axis('ij'); axis('xy')"_s));
        QVERIFY(!ax()->yReverse());

        // heatmap: labelled cells showing their values, with a colorbar.
        QVERIFY(run(u"heatmap(['a', 'b'], ['x', 'y', 'z'], [[1, 2], [3, 4], [5, 6]], 'Title', 'Heat')"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Image);
        QVERIFY(ax()->series()[0].cellText);
        QCOMPARE(ax()->ticks(0), (QList<double>{1, 2}));
        QCOMPARE(ax()->tickLabels(0), (QStringList{u"a"_s, u"b"_s}));
        QCOMPARE(ax()->tickLabels(1), (QStringList{u"x"_s, u"y"_s, u"z"_s}));
        QVERIFY(ax()->colorbar());
        QCOMPARE(ax()->grid(), 0);
        QCOMPARE(ax()->title(), u"Heat"_s);
        QVERIFY(ax()->yReverse());
        QVERIFY(run(u"heatmap([[1, 2]], 'CellLabelColor', 'none', 'ColorbarVisible', 'off')"_s));
        QVERIFY(!ax()->series()[0].cellText);
        QVERIFY(!ax()->colorbar());

        // colorbar, clim and ticks.
        QVERIFY(run(u"imagesc([[1, 2]]); colorbar(); clim([0, 4])"_s));
        QVERIFY(ax()->colorbar());
        QCOMPARE(ax()->colorMin(), 0.0);
        QCOMPARE(ax()->colorMax(), 4.0);
        QVERIFY(run(u"imagesc([[1, 2]]); colorbar(); clim([0, 4]); colorbar('off'); caxis('auto')"_s));
        QVERIFY(!ax()->colorbar());
        QCOMPARE(ax()->colorMax(), 2.0);
        QCOMPARE(printed(u"plot([1, 2]); xticks([0, 1, 2]); xticklabels(['a', 'b', 'c']); "
                         "yticks([5]); print(xticks().join(' '), yticks().join(' '))"_s),
                 u"0 1 2 5"_s);
        QCOMPARE(ax()->tickLabels(0), (QStringList{u"a"_s, u"b"_s, u"c"_s}));
        QVERIFY(run(u"plot([1, 2]); xticks([0, 1]); xticks('auto')"_s));
        QVERIFY(ax()->ticks(0).isEmpty());

        QVERIFY(fails(u"contour([[1, 2]])"_s));
        QVERIFY(fails(u"contour(peaks(5), 0)"_s));
        QVERIFY(fails(u"contour([1, 2, 3], [1, 2], peaks(3))"_s));
        QVERIFY(fails(u"imagesc([[1, 2], [3]])"_s));
        QVERIFY(fails(u"heatmap(['a'], ['x'], [[1, 2]])"_s));
        QVERIFY(fails(u"clim([2, 1])"_s));
        QVERIFY(fails(u"yticks([2, 1])"_s));
        QVERIFY(fails(u"axis('sideways')"_s));
    }

    void threeDimensions()
    {
        Calculator calc;
        ScriptEngine *script = calc.script();
        Figure *figure = script->figure();
        auto ax = [figure] { return figure->current(); };
        auto run = [&](const QString &code) {
            script->clearOutput();
            const bool ok = script->run(code);
            if (!ok)
                qWarning().noquote() << script->output();
            return ok;
        };
        auto fails = [&](const QString &code) {
            script->clearOutput();
            return !script->run(code) && script->output().contains(u"Error"_s);
        };
        using Kind = Axes::Kind;

        // plot3: lines through points in space, MATLAB's view of them.
        QVERIFY(run(u"plot3([1, 2, 3], [4, 5, 6], [7, 8, 9], 'r-o')"_s));
        QVERIFY(ax()->threeD());
        QVERIFY(ax()->fitted());
        QCOMPARE(ax()->series()[0].points[1], QPointF(2, 5));
        QCOMPARE(ax()->series()[0].zs, (QList<double>{7, 8, 9}));
        QCOMPARE(ax()->series()[0].color, u"#ff0000"_s);
        QCOMPARE(ax()->azimuth(), -37.5);
        QCOMPARE(ax()->elevation(), 30.0);
        // Rows of matrices are series; one row goes with all.
        QVERIFY(run(u"plot3([1, 2], [[1, 2], [3, 4]], [[5, 6], [7, 8]], 'LineWidth', 2)"_s));
        QCOMPARE(ax()->count(), 2);
        QCOMPARE(ax()->series()[1].points[0], QPointF(1, 3));
        QCOMPARE(ax()->series()[1].lineWidth, 2.0);
        // A plain plot on held 3D axes joins them; without hold it is 2D.
        QVERIFY(run(u"plot3([1], [1], [1]); hold('on'); plot([1, 2])"_s));
        QVERIFY(ax()->threeD());
        QVERIFY(run(u"plot3([1], [1], [1]); plot([1, 2])"_s));
        QVERIFY(!ax()->threeD());
        QVERIFY(fails(u"plot3([1, 2], [1, 2])"_s));
        QVERIFY(fails(u"plot3([1, 2], [1, 2], [1])"_s));

        // scatter3 takes what scatter takes, with z.
        QVERIFY(run(u"scatter3([1, 2], [3, 4], [5, 6], 100, 'r', 'filled')"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Scatter);
        QCOMPARE(ax()->series()[0].zs, (QList<double>{5, 6}));
        QCOMPARE(ax()->series()[0].markerSize, 10.0);
        QCOMPARE(ax()->series()[0].markerFace, u"fill"_s);
        QVERIFY(fails(u"scatter3([1, 2], [3, 4], [5])"_s));

        // surf and mesh: a grid of points, row by row, colored by height.
        QVERIFY(run(u"surf([[1, 2, 3], [4, 5, 6]])"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Surface);
        QCOMPARE(ax()->series()[0].columns, 3);
        QCOMPARE(ax()->series()[0].points[4], QPointF(2, 2));
        QCOMPARE(ax()->series()[0].zs[4], 5.0);
        QCOMPARE(ax()->series()[0].faceColor, u"flat"_s);
        QVERIFY(ax()->series()[0].edgeColor.isEmpty());
        QCOMPARE(ax()->colorMin(), 1.0);
        QCOMPARE(ax()->colorMax(), 6.0);
        QVERIFY(ax()->threeD());
        QVERIFY(run(u"const [X, Y] = meshgrid([0, 10, 20], [5, 6]); "
                    "surf(X, Y, peaks(X, Y), [[1, 1, 1], [2, 2, 2]], 'EdgeColor', 'none', 'FaceAlpha', 0.5)"_s));
        QCOMPARE(ax()->series()[0].points[5], QPointF(20, 6));
        QCOMPARE(ax()->series()[0].colorValues[5], 2.0);
        QCOMPARE(ax()->series()[0].edgeColor, u"none"_s);
        QCOMPARE(ax()->series()[0].faceAlpha, 0.5);
        QVERIFY(run(u"surf([0, 1, 2], [5, 6], [[1, 2, 3], [4, 5, 6]], 'FaceColor', 'interp')"_s));
        QCOMPARE(ax()->series()[0].points[3], QPointF(0, 6));
        QCOMPARE(ax()->series()[0].faceColor, u"interp"_s);
        QVERIFY(run(u"mesh(peaks(10))"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Mesh);
        QCOMPARE(ax()->series()[0].faceColor, u"background"_s);
        QCOMPARE(ax()->series()[0].edgeColor, u"flat"_s);
        QVERIFY(run(u"surf(peaks(10)); shading('interp')"_s));
        QCOMPARE(ax()->series()[0].faceColor, u"interp"_s);
        QCOMPARE(ax()->series()[0].edgeColor, u"none"_s);
        QVERIFY(run(u"surf(peaks(10)); shading('flat'); shading('faceted')"_s));
        QCOMPARE(ax()->series()[0].faceColor, u"flat"_s);
        QVERIFY(ax()->series()[0].edgeColor.isEmpty());
        QVERIFY(run(u"fsurf((x, y) => x * y, [0, 1])"_s));
        QCOMPARE(ax()->series()[0].columns, 35);
        QCOMPARE(ax()->series()[0].zs.last(), 1.0);
        QVERIFY(run(u"fmesh((x, y) => x + y)"_s));
        QCOMPARE(ax()->series()[0].kind, Kind::Mesh);
        QCOMPARE(ax()->series()[0].points.first(), QPointF(-5, -5));
        QVERIFY(fails(u"surf([[1, 2]])"_s));
        QVERIFY(fails(u"surf([[1, 2], [3, 4]], [[1, 2]])"_s));
        QVERIFY(fails(u"surf([1, 2, 3], [1, 2], [[1, 2], [3, 4]])"_s));
        QVERIFY(fails(u"surf(peaks(3), 'FaceColor', 'shiny')"_s));
        QVERIFY(fails(u"fsurf('x * y')"_s));
        QVERIFY(fails(u"shading('glossy')"_s));

        // view, zlabel, zlim and 3D limits.
        script->clearOutput();
        QVERIFY(run(u"surf(peaks(5)); view(45, 60); zlabel('height'); zlim([-10, 10]); print(view().join(' '))"_s));
        QVERIFY(script->output().contains(u"45 60"_s));
        QCOMPARE(ax()->zLabel(), u"height"_s);
        QCOMPARE(ax()->zLimits(), (QList<double>{-10, 10}));
        QVERIFY(run(u"surf(peaks(5)); view(2)"_s));
        QCOMPARE(ax()->azimuth(), 0.0);
        QCOMPARE(ax()->elevation(), 90.0);
        QVERIFY(run(u"surf(peaks(5)); view([10, 120]); axis([0, 1, 0, 2, 0, 3])"_s));
        QCOMPARE(ax()->elevation(), 90.0);
        QCOMPARE(ax()->zLimits(), (QList<double>{0, 3}));
        QCOMPARE(ax()->limits()[3], 2.0);
        QVERIFY(run(u"surf(peaks(5)); view(30, 20); view(3)"_s));
        QCOMPARE(ax()->azimuth(), -37.5);
        QVERIFY(fails(u"view(1)"_s));
        QVERIFY(fails(u"zlim([2, 1])"_s));
        QVERIFY(fails(u"axis([0, 1, 0, 1, 2, 1])"_s));
    }

    void bitField()
    {
        Calculator calc;
        auto bits = [&calc](const QString &text) { return calc.bitField(text).value(u"bits"_s).toString(); };
        QCOMPARE(bits(u"5"_s), QString(61, u'0') + u"101"_s);
        QCOMPARE(bits(u"-1"_s), QString(64, u'1'));
        QCOMPARE(bits(u"-2"_s), QString(63, u'1') + u'0');
        QVERIFY(calc.bitField(u"-2"_s).value(u"negative"_s).toBool());
        QCOMPARE(bits(u"2^63"_s), u'1' + QString(63, u'0'));
        QCOMPARE(bits(u"2^64 - 1"_s), QString(64, u'1'));
        QCOMPARE(bits(u"2^53 + 1"_s), u"00000000001"_s + QString(52, u'0') + u'1');
        // Not a whole number, or too large, or not a number: no bits.
        QVERIFY(calc.bitField(u"0.5"_s).isEmpty());
        QVERIFY(calc.bitField(u"2^64"_s).isEmpty());
        QVERIFY(calc.bitField(u"[1 2]"_s).isEmpty());
        QVERIFY(calc.bitField(u"3 m"_s).isEmpty());
        QVERIFY(calc.bitField(u"1 +"_s).isEmpty());
        // Empty: the last result.
        calc.evaluate(u"12"_s);
        QCOMPARE(bits(QString()), QString(60, u'0') + u"1100"_s);
        // Back to text, signed when the highest bit is set.
        QCOMPARE(calc.bitsText(QString(61, u'0') + u"110"_s, true), u"6"_s);
        QCOMPARE(calc.bitsText(QString(64, u'1'), true), u"-1"_s);
        QCOMPARE(calc.bitsText(QString(64, u'1'), false), u"18446744073709551615"_s);
        QCOMPARE(calc.bitsText(u'0' + QString(63, u'1'), true), u"9223372036854775807"_s);
        calc.setResultFormat(Calculator::Hexadecimal);
        QCOMPARE(calc.bitsText(QString(56, u'0') + u"11111111"_s, true), u"0xff"_s);
        QCOMPARE(calc.bitsText(QString(64, u'1'), false), u"0xffffffffffffffff"_s);
        QVERIFY(calc.bitsText(u"2"_s, true).isEmpty());
    }

    void unitLists()
    {
        Calculator calc;
        // A unit a row, found by any of its names.
        NameListModel *units = calc.units();
        units->setFilter(u"feet"_s);
        QCOMPARE(units->count(), 1);
        QCOMPARE(units->nameAt(0), u"ft"_s);
        QCOMPARE(units->data(units->index(0), NameListModel::ValueRole).toString(), u"0.3048 m"_s);
        units->setFilter(u"Celsius"_s);
        QCOMPARE(units->data(units->index(0), NameListModel::ValueRole).toString(), u"x + 273.15 K"_s);
        // And in completions, unless a variable has the name.
        auto completes = [&calc](const QString &prefix, const QString &text) {
            const QVariantList list = calc.completions(prefix);
            return std::any_of(list.cbegin(), list.cend(), [&text](const QVariant &v) {
                return v.toMap().value(u"text"_s) == text && v.toMap().value(u"detail"_s).toString().startsWith(u"Unit"_s);
            });
        };
        QVERIFY(completes(u"kW"_s, u"kWh"_s));
        QVERIFY(completes(u"°"_s, u"°C"_s));
        calc.evaluate(u"kWh = 3"_s);
        QVERIFY(!completes(u"kW"_s, u"kWh"_s));
    }

    void units()
    {
        Calculator calc;
        auto shown = [&calc](const QString &text) {
            calc.evaluate(text);
            return calc.error().isEmpty() ? calc.ans() : calc.error();
        };
        QCOMPARE(shown(u"3 feet in meters"_s), u"0.9144 meters"_s);
        QCOMPARE(shown(u"3 ft -> cm"_s), u"91.44 cm"_s);
        QCOMPARE(shown(u"3 ft"_s), u"0.9144 m"_s);
        QCOMPARE(shown(u"90 km/h in m/s"_s), u"25 m/s"_s);
        QCOMPARE(shown(u"90 kmh"_s), u"25 m/s"_s);
        QCOMPARE(shown(u"2 m * 3 m"_s), u"6 m²"_s);
        QCOMPARE(shown(u"10 N * 2 m"_s), u"20 J"_s);
        QCOMPARE(shown(u"1 kWh in J"_s), u"3600000 J"_s);
        QCOMPARE(shown(u"5 kg * 9.81 m/s^2"_s), u"49.05 N"_s);
        QCOMPARE(shown(u"9.81 m/s^2"_s), u"9.81 m/s²"_s);
        QCOMPARE(shown(u"sqrt(16 m^2)"_s), u"4 m"_s);
        QCOMPARE(shown(u"1 / (2 s)"_s), u"0.5 Hz"_s);
        QCOMPARE(shown(u"1 m + 20 cm"_s), u"1.2 m"_s);
        QCOMPARE(shown(u"(1 m + 20 cm) in cm"_s), u"120 cm"_s);
        QCOMPARE(shown(u"6 m / (2 m)"_s), u"3"_s);
        // A number and its unit are one quantity.
        QCOMPARE(shown(u"6 m / 2 m"_s), u"3"_s);
        QCOMPARE(shown(u"100 km / 2 h in kmh"_s), u"50 kmh"_s);
        QCOMPARE(shown(u"1 / 2 s"_s), u"0.5 Hz"_s);
        QCOMPARE(shown(u"6 m^2 / 2 m"_s), u"3 m"_s);
        // Temperatures on scales that start elsewhere.
        QCOMPARE(shown(u"20 °C"_s), u"20 °C"_s);
        QCOMPARE(shown(u"20 °C in K"_s), u"293.15 K"_s);
        QCOMPARE(shown(u"300 K in °C"_s), u"26.85 °C"_s);
        QCOMPARE(shown(u"98.6 °F in °C"_s), u"37 °C"_s);
        QCOMPARE(shown(u"-40 degC in degF"_s), u"-40 degF"_s);
        QCOMPARE(shown(u"30 °C - 20 °C"_s), u"10 K"_s);
        QCOMPARE(shown(u"(20 m) °C"_s), u"20 m·K"_s);
        // More functions that know what to do with units.
        QCOMPARE(shown(u"gcd(6 m, 4 m)"_s), u"2 m"_s);
        QCOMPARE(shown(u"7 m mod 2 m"_s), u"1 m"_s);
        QCOMPARE(shown(u"atan2(1 m, 1 m)"_s).left(8), u"0.785398"_s);
        QCOMPARE(shown(u"prod([2 3] m)"_s), u"6 m²"_s);
        QCOMPARE(shown(u"det([2 0; 0 3] m)"_s), u"6 m²"_s);
        QCOMPARE(shown(u"inv(2 s)"_s), u"0.5 Hz"_s);
        QCOMPARE(shown(u"trapz([0 1 2] s, [0 2 4] m/s)"_s), u"4 m"_s);
        QCOMPARE(shown(u"[1 2 3] m in cm"_s), u"[100, 200, 300] cm"_s);
        QCOMPARE(shown(u"sum([1 m, 20 cm])"_s), u"1.2 m"_s);
        QCOMPARE(shown(u"2 h + 30 min in min"_s), u"150 min"_s);
        QCOMPARE(shown(u"1 lb in g"_s), u"453.59237 g"_s);
        QCOMPARE(shown(u"1 atm in psi"_s), u"14.695948775513448725503472157154729689217877000033 psi"_s);
        QCOMPARE(shown(u"3 m > 2 ft"_s), u"1"_s);
        // Wrong kinds of quantity are errors.
        QCOMPARE(shown(u"1 m + 1 s"_s), u"The units differ: m and s"_s);
        QCOMPARE(shown(u"1 m + 1"_s), u"The units differ: m and a plain number"_s);
        QCOMPARE(shown(u"3 m in s"_s), u"A value in m cannot be shown in s: the units differ, m and s"_s);
        QCOMPARE(shown(u"3 in 2"_s), u"After in comes a unit: 3 ft in cm"_s);
        QCOMPARE(shown(u"sin(3 m)"_s), u"sin needs plain numbers, not m"_s);
        QCOMPARE(shown(u"sqrt(2 m)"_s), u"sqrt of m has no unit"_s);
        QCOMPARE(shown(u"(2 m)!"_s), u"! needs a plain number, not m"_s);
        // A variable hides a unit of its name.
        QCOMPARE(shown(u"m = 5"_s), u"5"_s);
        QCOMPARE(shown(u"2 m"_s), u"10"_s);
        // Quantities in variables, and their elements.
        QCOMPARE(shown(u"d = [1 2 3] km"_s), u"[1000, 2000, 3000] m"_s);
        QCOMPARE(shown(u"d(2) in km"_s), u"2 km"_s);
        QCOMPARE(shown(u"speed = 100 km / (2 h)"_s), u"13.888888888888888888888888888888888888888888888889 m/s"_s);
        QCOMPARE(shown(u"speed in kmh"_s), u"50 kmh"_s);
        QCOMPARE(calc.preview(u"speed * 3 s"_s), u"41.666666666666666666666666666666666666666666666667 m"_s);
    }

    void statementsAndAssignments()
    {
        Calculator calc;
        // Statements apart by ; go in as entries of their own.
        QVERIFY(calc.evaluate(u"v = 0:10; v(v > 6)"_s));
        QCOMPARE(calc.history()->count(), 2);
        QCOMPARE(calc.history()->expressionAt(0), u"v = 0:10"_s);
        QCOMPARE(resultAt(calc, 1), u"[7, 8, 9, 10]"_s);
        QCOMPARE(calc.preview(u"w = [1 2; 3 4]; w(2, :)"_s), u"[3, 4]"_s);
        QCOMPARE(calc.history()->count(), 2);
        // A trailing ; is no statement.
        QVERIFY(calc.evaluate(u"a = 1;"_s));
        QCOMPARE(calc.history()->count(), 3);
        // Up to the first that fails.
        QVERIFY(!calc.evaluate(u"b = 1 / 0; c = 2"_s));
        QCOMPARE(calc.history()->count(), 4);

        // Elements assigned, the variable before them changed.
        QVERIFY(calc.evaluate(u"u = [1, 2, 3]"_s));
        QVERIFY(calc.evaluate(u"u(2) = 20"_s));
        QCOMPARE(calc.ans(), u"[1, 20, 3]"_s);
        QVERIFY(calc.evaluate(u"u(end + 1) = 4"_s));
        QCOMPARE(calc.ans(), u"[1, 20, 3, 4]"_s);
        QVERIFY(calc.evaluate(u"u(u > 3) = 0"_s));
        QCOMPARE(calc.ans(), u"[1, 0, 3, 0]"_s);
        QVERIFY(calc.evaluate(u"u(1) = []"_s));
        QCOMPARE(calc.ans(), u"[0, 3, 0]"_s);
        QVERIFY(calc.evaluate(u"s = u * 2"_s));
        QCOMPARE(calc.ans(), u"[0, 6, 0]"_s);
        // Editing the first entry carries through every one after it.
        const int first = 4;
        QCOMPARE(calc.history()->expressionAt(first), u"u = [1, 2, 3]"_s);
        QVERIFY(calc.edit(first, u"u = [1, 2, -3]"_s));
        QCOMPARE(resultAt(calc, first + 1), u"[1, 20, -3]"_s);
        QCOMPARE(calc.ans(), u"[0, -6, 0]"_s);
        // Matrices: a row, a column, growing, and rows taken out.
        QVERIFY(calc.evaluate(u"M = eye(2)"_s));
        QVERIFY(calc.evaluate(u"M(2, :) = [5, 6]"_s));
        QCOMPARE(calc.ans(), u"[1, 0; 5, 6]"_s);
        QVERIFY(calc.evaluate(u"M(3, 3) = 9"_s));
        QCOMPARE(calc.ans(), u"[1, 0, 0; 5, 6, 0; 0, 0, 9]"_s);
        QVERIFY(calc.evaluate(u"M(:, 1) = []"_s));
        QCOMPARE(calc.ans(), u"[0, 0; 6, 0; 0, 9]"_s);
        QVERIFY(!calc.evaluate(u"M(1, 1) = []"_s));
        QCOMPARE(calc.error(), u"Only whole rows or columns can be taken out: A(2, :) = []"_s);
        // A failed assignment holds the name, as x = 1 / 0 would.
        QVERIFY(!calc.evaluate(u"M(1, 1) = 2"_s));
        QCOMPARE(calc.error(), u"M has an error"_s);
        QVERIFY(!calc.evaluate(u"E = eye(2); E(1:2, 1) = [1, 2, 3]"_s));
        QCOMPARE(calc.error(), u"3 elements cannot go into 2 places"_s);
        // A new name starts empty; a function stays a function.
        QVERIFY(calc.evaluate(u"z(3) = 1"_s));
        QCOMPARE(calc.ans(), u"[0, 0, 1]"_s);
        QVERIFY(calc.evaluate(u"f(x) = x^2"_s));
        QVERIFY(calc.evaluate(u"f(3)"_s));
        QCOMPARE(calc.ans(), u"9"_s);
        // A variable with a name in parentheses: its elements.
        QVERIFY(calc.evaluate(u"k = 2"_s));
        QVERIFY(calc.evaluate(u"z(k) = 7"_s));
        QCOMPARE(calc.ans(), u"[0, 7, 1]"_s);
        QVERIFY(calc.evaluate(u"q = 5; q(2) = 3"_s));
        QCOMPARE(calc.ans(), u"[5, 3]"_s);

        // Several outputs.
        QVERIFY(calc.evaluate(u"[r, c] = size(ones(2, 3))"_s));
        QCOMPARE(calc.preview(u"r"_s), u"2"_s);
        QCOMPARE(calc.preview(u"c"_s), u"3"_s);
        // The history shows each of them, named, a matrix as a grid.
        const auto outputs = [&calc]() {
            return roleAt(calc, calc.history()->count() - 1, HistoryModel::OutputsRole).toList();
        };
        QCOMPARE(outputs().size(), 2);
        QCOMPARE(outputs()[0].toMap().value(u"name"_s).toString(), u"r"_s);
        QCOMPARE(outputs()[1].toMap().value(u"result"_s).toString(), u"3"_s);
        QVERIFY(calc.evaluate(u"[V, D] = eig([2 0; 0 3])"_s));
        QCOMPARE(outputs()[0].toMap().value(u"name"_s).toString(), u"V"_s);
        QCOMPARE(outputs()[1].toMap().value(u"name"_s).toString(), u"D"_s);
        QCOMPARE(outputs()[1].toMap().value(u"grid"_s).toList().size(), 2);
        // In the base asked for, as results are.
        calc.setResultFormat(Calculator::Hexadecimal);
        QCOMPARE(outputs()[1].toMap().value(u"grid"_s).toList().value(1).toStringList().value(1), u"0x3"_s);
        calc.setResultFormat(Calculator::General);
        QVERIFY(calc.evaluate(u"[m, i] = max([3, 9, 4])"_s));
        QCOMPARE(calc.preview(u"[m, i]"_s), u"[9, 2]"_s);
        QVERIFY(calc.evaluate(u"[~, j] = min([3, 9, 1])"_s));
        QCOMPARE(calc.preview(u"j"_s), u"3"_s);
        QVERIFY(!calc.evaluate(u"[x1, x2] = sqrt(4)"_s));
        QCOMPARE(calc.error(), u"sqrt gives one value, not 2"_s);
        QVERIFY(!calc.evaluate(u"[x1, x2] = 1 + 2"_s));
    }

    void textCellsAndBlocks()
    {
        Calculator calc;
        // Text, joined by + and in brackets, compared, picked from.
        QVERIFY(calc.evaluate(u"name = \"reckon\""_s));
        QCOMPARE(resultAt(calc, 0), u"\"reckon\""_s);
        QVERIFY(calc.evaluate(u"\"Hi, \" + name + \"!\""_s));
        QCOMPARE(calc.ans(), u"\"Hi, reckon!\""_s);
        QVERIFY(calc.evaluate(u"[\"x = \" 2.5]"_s));
        QCOMPARE(calc.ans(), u"\"x = 2.5\""_s);
        QVERIFY(calc.evaluate(u"name(1:3)"_s));
        QCOMPARE(calc.ans(), u"\"rec\""_s);
        QVERIFY(calc.evaluate(u"name == \"reckon\""_s));
        QCOMPARE(calc.ans(), u"1"_s);
        QVERIFY(calc.evaluate(u"\"say \"\"hi\"\"\""_s));
        QCOMPARE(calc.ans(), u"\"say \"\"hi\"\"\""_s);
        QVERIFY(!calc.evaluate(u"sin(name)"_s));
        QCOMPARE(calc.error(), u"sin needs numbers, not text"_s);
        QVERIFY(!calc.evaluate(u"-name"_s));
        QCOMPARE(calc.error(), u"- needs a number, not text"_s);
        QVERIFY(!calc.evaluate(u"name * 2"_s));
        QCOMPARE(calc.error(), u"text * a number makes no sense"_s);

        // Cells hold values of any kind.
        QVERIFY(calc.evaluate(u"c = {1, \"two\", [3 4]}"_s));
        QCOMPARE(calc.ans(), u"{1, \"two\", [3, 4]}"_s);
        QVERIFY(calc.evaluate(u"c{2}"_s));
        QCOMPARE(calc.ans(), u"\"two\""_s);
        QVERIFY(calc.evaluate(u"c(2:3)"_s));
        QCOMPARE(calc.ans(), u"{\"two\", [3, 4]}"_s);
        QVERIFY(calc.evaluate(u"[c, {5}]"_s));
        QCOMPARE(calc.ans(), u"{1, \"two\", [3, 4], 5}"_s);

        // Blocks: for, while, if, which give each name they assign.
        QVERIFY(calc.evaluate(u"s = 0"_s));
        QVERIFY(calc.evaluate(u"for k = 1:4, s = s + k; end"_s));
        QCOMPARE(calc.preview(u"s"_s), u"10"_s);
        QCOMPARE(calc.preview(u"k"_s), u"4"_s);
        QVERIFY(calc.evaluate(u"n = 27; steps = 0; while n != 1, if n mod 2 == 0, n = n / 2; else n = 3n + 1; end, steps = steps + 1; end"_s));
        QCOMPARE(calc.preview(u"steps"_s), u"111"_s);
        QVERIFY(calc.evaluate(u"for k = 1:5, v(k) = k^2; end"_s));
        QCOMPARE(calc.preview(u"v"_s), u"[1, 4, 9, 16, 25]"_s);
        QVERIFY(calc.evaluate(u"for k = 1:10, if k > 3, break, end, last = k; end"_s));
        QCOMPARE(calc.preview(u"last"_s), u"3"_s);
        QVERIFY(calc.evaluate(u"if 2 > 1, \"yes\", else \"no\", end"_s));
        QCOMPARE(calc.ans(), u"\"yes\""_s);
        // They follow what they read, as other entries do.
        QVERIFY(calc.evaluate(u"s = 100"_s));
        QCOMPARE(calc.preview(u"s"_s), u"100"_s);
        QVERIFY(!calc.evaluate(u"while 1, end"_s));
        QVERIFY(calc.error().contains(u"million"_s));
        QVERIFY(!calc.evaluate(u"for k = 1:3, s = k"_s));
    }

    void algebraOnText()
    {
        Calculator calc;
        const auto ans = [&calc](const QString &text) {
            if (!calc.evaluate(text))
                return u"error: "_s + calc.error();
            return calc.ans();
        };
        // Derivatives, simplified, with exact fractions.
        QCOMPARE(ans(u"diff(\"x^2 sin(x)\")"_s), u"\"x^2 cos(x) + 2 x sin(x)\""_s);
        QCOMPARE(ans(u"diff(\"x^3\", 2)"_s), u"\"6 x\""_s);
        QCOMPARE(ans(u"diff(\"a t^2 + b t\", \"t\")"_s), u"\"2 a t + b\""_s);
        QCOMPARE(ans(u"diff(\"sqrt(x)\")"_s), u"\"1/(2 sqrt(x))\""_s);
        QCOMPARE(ans(u"diff(\"ln(x^2 + 1)\")"_s), u"\"2 x/(x^2 + 1)\""_s);
        QCOMPARE(ans(u"diff(\"exp(2x)\")"_s), u"\"2 exp(2 x)\""_s);
        QCOMPARE(ans(u"diff(\"x/3\")"_s), u"\"1/3\""_s);
        QVERIFY(calc.evaluate(u"f(x) = x^3 - x"_s));
        QCOMPARE(ans(u"diff(\"f(x)\")"_s), u"\"3 x^2 - 1\""_s);
        QCOMPARE(ans(u"diff([1 4 9])"_s), u"[3, 5]"_s);
        QCOMPARE(ans(u"diff(\"gamma(x)\")"_s), u"error: diff does not know the derivative of gamma"_s);
        // Simplified and multiplied out.
        QCOMPARE(ans(u"simplify(\"x + x/2 - 0.5 x\")"_s), u"\"x\""_s);
        QCOMPARE(ans(u"simplify(\"(x + 1)^2 - x^2\")"_s), u"\"2 x + 1\""_s);
        QCOMPARE(ans(u"simplify(\"sqrt(8) / 2\")"_s), u"\"sqrt(2)\""_s);
        QCOMPARE(ans(u"expand(\"(x + 1)^3\")"_s), u"\"x^3 + 3 x^2 + 3 x + 1\""_s);
        // Solved: numbers where only numbers are left.
        QCOMPARE(ans(u"r = solve(\"x^2 = 2\")"_s), u"[-1.4142135623731, 1.4142135623731]"_s);
        QCOMPARE(ans(u"r(2)^2"_s), u"2"_s);
        QCOMPARE(ans(u"solve(\"x^2 - 5x + 6\")"_s), u"[2, 3]"_s);
        QCOMPARE(ans(u"solve(\"x^3 - 6x^2 + 11x - 6 = 0\")"_s), u"[1, 2, 3]"_s);
        QCOMPARE(ans(u"solve(\"2^x = 8\")"_s), u"3"_s);
        QCOMPARE(ans(u"solve(\"a x + b = 0\", \"x\")"_s), u"\"-b/a\""_s);
        QCOMPARE(ans(u"solve(\"x^2 + 1 = 0\")"_s), u"error: The equation has no real solution"_s);
        QVERIFY(ans(u"solve(\"cos(x) = x\")"_s).startsWith(u"0.739085133215160641655312087673873404013411758900"_s));
        QCOMPARE(ans(u"solve(\"x^5 - x - 1\")"_s).left(12), u"1.1673039782"_s);
    }

    void currencies()
    {
        Calculator calc;
        const auto ans = [&calc](const QString &text) {
            if (!calc.evaluate(text))
                return u"error: "_s + calc.error();
            return calc.ans();
        };
        // Off, a currency says where to turn the rates on, and nothing
        // goes online.
        QVERIFY(!calc.currencyRates());
        QCOMPARE(ans(u"10 USD"_s),
                 u"error: Currencies need the exchange rates: turn them on under Settings › Currency Rates"_s);
        QVERIFY(calc.evaluate(u"price = 20 GBP"_s) == false);

        const QByteArray xml = "<?xml version='1.0' encoding='UTF-8'?>"
                               "<gesmes:Envelope xmlns:gesmes='http://www.gesmes.org/xml/2002-08-01'"
                               " xmlns='http://www.ecb.int/vocabulary/2002-08-01/eurofxref'>"
                               "<gesmes:subject>Reference rates</gesmes:subject>"
                               "<Cube><Cube time='2026-12-09'>"
                               "<Cube currency='USD' rate='1.25'/>"
                               "<Cube currency='JPY' rate='160.5'/>"
                               "<Cube currency='GBP' rate='0.8'/>"
                               "</Cube></Cube></gesmes:Envelope>";
        const auto table = CurrencyRates::parse(xml);
        QVERIFY(table);
        QCOMPARE(table->date, QDate(2026, 12, 9));
        QCOMPARE(table->perEuro.size(), 3);
        QVERIFY(!CurrencyRates::parse("<html>Not here</html>"));

        // With rates, entries made before follow.
        QVERIFY(calc.rates()->load(xml));
        QCOMPARE(calc.currencyStatus().left(9), u"Rates of "_s);
        QCOMPARE(ans(u"price"_s), u"25 EUR"_s);
        QCOMPARE(ans(u"10 USD in EUR"_s), u"8 EUR"_s);
        QCOMPARE(ans(u"10 EUR in USD"_s), u"12.5 USD"_s);
        QCOMPARE(ans(u"100 GBP in USD"_s), u"156.25 USD"_s);
        QCOMPARE(ans(u"3 USD/kg * 2 kg in USD"_s), u"6 USD"_s);
        QCOMPARE(ans(u"10 CHF"_s), u"error: The ECB has no rate for CHF today"_s);
        QCOMPARE(ans(u"1 USD + 1 m"_s).left(6), u"error:"_s);
        setCurrencyProblem(u"Currencies need the exchange rates: turn them on under Settings › Currency Rates"_s);
    }

    void derivativesOdesAndSystems()
    {
        Calculator calc;
        const auto ans = [&calc](const QString &text) {
            if (!calc.evaluate(text))
                return u"error: "_s + calc.error();
            return calc.ans();
        };
        // Derivatives to many digits.
        QCOMPARE(ans(u"derivative(@(x) x^3, 2)"_s), u"12"_s);
        QCOMPARE(ans(u"derivative(@(x) x^3, 2, 2)"_s), u"12"_s);
        QVERIFY(ans(u"derivative(sin, 1)"_s).startsWith(u"0.54030230586813971740093660744297660373231"_s));
        QCOMPARE(ans(u"derivative(@(x) exp(x), [0 1])"_s), u"[1, 2.71828182845905]"_s);
        QVERIFY(calc.evaluate(u"g(x) = x^2 sin(x)"_s));
        QVERIFY(ans(u"derivative(g, pi)"_s).startsWith(u"-9.869604401089358618834490999876151135313"_s));

        // y' = -y from 1: e^-t.
        QVERIFY(calc.evaluate(u"[t, y] = ode45(@(t, y) -y, [0 1], 1)"_s));
        QCOMPARE(calc.preview(u"t(end)"_s), u"1"_s);
        QVERIFY(calc.preview(u"y(end)"_s).startsWith(u"0.36787944117"_s));
        // At the times asked for, and a system: a harmonic oscillator.
        QVERIFY(calc.evaluate(u"[t, y] = ode45(@(t, y) [y(2); -y(1)], [0, pi/2, pi], [0; 1])"_s));
        QCOMPARE(calc.preview(u"size(y)"_s), u"[3, 2]"_s);
        QVERIFY(calc.preview(u"abs(y(2, 1) - 1) < 1e-8"_s) == u"1"_s);
        QVERIFY(calc.preview(u"abs(y(3, 1)) < 1e-8"_s) == u"1"_s);
        QCOMPARE(ans(u"ode45(@(t, y) [1 2], [0 1], 1)"_s), u"error: ode45 needs the function to give 1 numbers, not 2"_s);

        // Systems of equations.
        QVERIFY(calc.evaluate(u"v = fsolve(@(v) [v(1)^2 + v(2)^2 - 4; v(1) - v(2)], [1; 1])"_s));
        QVERIFY(calc.preview(u"v(1)"_s).startsWith(u"1.414213562373095048801688724209698078569"_s));
        QCOMPARE(ans(u"fsolve(@(x) x^3 - 8, 1)"_s), u"2"_s);
        QCOMPARE(ans(u"fsolve(@(x) x^2 + 1, 1)"_s).left(13), u"error: fsolve"_s);
        QCOMPARE(ans(u"integral(@(x, y) x, 0, 1)"_s), u"error: integral needs a function of one variable: @(x) …"_s);
    }

    void textAndDateFunctions()
    {
        Calculator calc;
        const auto ans = [&calc](const QString &text) {
            if (!calc.evaluate(text))
                return u"error: "_s + calc.error();
            return calc.ans();
        };
        QCOMPARE(ans(u"upper(\"abc\")"_s), u"\"ABC\""_s);
        QCOMPARE(ans(u"length(\"abcd\")"_s), u"4"_s);
        QCOMPARE(ans(u"numel({1, 2, 3})"_s), u"3"_s);
        QCOMPARE(ans(u"strsplit(\"a b  c\")"_s), u"{\"a\", \"b\", \"c\"}"_s);
        QCOMPARE(ans(u"strjoin({\"a\", \"b\"}, \"-\")"_s), u"\"a-b\""_s);
        QCOMPARE(ans(u"strrep(\"1,5\", \",\", \".\")"_s), u"\"1.5\""_s);
        QCOMPARE(ans(u"str2double(\"2.5\") * 2"_s), u"5"_s);
        QCOMPARE(ans(u"strfind(\"abcabc\", \"bc\")"_s), u"[2, 5]"_s);
        QCOMPARE(ans(u"sprintf(\"%.2f m and %d\", pi, 7)"_s), u"\"3.14 m and 7\""_s);
        QCOMPARE(ans(u"sprintf(\"%d,\", [1 2 3])"_s), u"\"1,2,3,\""_s);
        QCOMPARE(ans(u"sprintf(\"%5.1f|%-4d|\", 2.25, 3)"_s), u"\"  2.3|3   |\""_s);
        QCOMPARE(ans(u"regexprep(\"2026-12-10\", \"(\\d+)-(\\d+)-(\\d+)\", \"$3.$2.$1\")"_s), u"\"10.12.2026\""_s);
        QCOMPARE(ans(u"string(2/3)"_s), u"\"0.666666666666667\""_s);
        QCOMPARE(ans(u"num2str(pi, 4)"_s), u"\"3.142\""_s);

        // Dates: told apart, moved by times and days, taken apart.
        QCOMPARE(ans(u"d = date(2026, 12, 24)"_s), u"2026-12-24"_s);
        QCOMPARE(ans(u"date(\"2026-12-24 18:30\")"_s), u"2026-12-24 18:30:00"_s);
        QCOMPARE(ans(u"d + 7"_s), u"2026-12-31"_s);
        QCOMPARE(ans(u"d + 36 h"_s), u"2026-12-25 12:00:00"_s);
        QCOMPARE(ans(u"date(2027, 1, 1) - d"_s), u"8 d"_s);
        QCOMPARE(ans(u"(date(2027, 1, 1) - d) in h"_s), u"192 h"_s);
        QCOMPARE(ans(u"weekday(d)"_s), u"5"_s);
        QCOMPARE(ans(u"[year(d), month(d), day(d)]"_s), u"[2026, 12, 24]"_s);
        QCOMPARE(ans(u"datestr(d, \"dd.MM.yyyy\")"_s), u"\"24.12.2026\""_s);
        QCOMPARE(ans(u"date(2027, 1, 1) > d"_s), u"1"_s);
        QVERIFY(ans(u"now - today"_s).endsWith(u" d"_s));
        QCOMPARE(ans(u"date(2026, 2, 30)"_s), u"error: There is no day 2026-2-30"_s);
        QCOMPARE(ans(u"d * 2"_s), u"error: a date * a number makes no sense"_s);
        // A date saved reads back.
        QCOMPARE(calc.history()->data(calc.history()->index(0), HistoryModel::ValueRole).isValid(), true);
    }

    void vectorsInTheCalculator()
    {
        Calculator calc;
        QVERIFY(calc.evaluate(u"v = 1:4"_s));
        QCOMPARE(resultAt(calc, 0), u"[1, 2, 3, 4]"_s);
        QCOMPARE(roleAt(calc, 0, HistoryModel::ValueRole).toList().size(), 4);
        QVERIFY(calc.evaluate(u"v.^2"_s));
        QCOMPARE(calc.ans(), u"[1, 4, 9, 16]"_s);
        QVERIFY(calc.evaluate(u"sum(ans)"_s));
        QCOMPARE(calc.ans(), u"30"_s);
        QCOMPARE(calc.preview(u"v * 10"_s), u"[10, 20, 30, 40]"_s);
        // NaN and Inf are elements like any other; on their own, errors.
        QVERIFY(calc.evaluate(u"1 ./ (v - 1)"_s));
        QCOMPARE(resultAt(calc, 3), u"[∞, 1, 0.5, 0.333333333333333]"_s);
        // Long ones show their start and end.
        QVERIFY(calc.evaluate(u"0:100"_s));
        QCOMPARE(resultAt(calc, 4), u"[0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, "
                                    "22, 23, 24, 25, 26, 27, …, 99, 100]"_s);
        // The format applies to each element.
        calc.setResultFormat(Calculator::Hexadecimal);
        QCOMPARE(resultAt(calc, 0), u"[0x1, 0x2, 0x3, 0x4]"_s);
        calc.setResultFormat(Calculator::General);
        // Editing a vector updates what depends on it.
        QVERIFY(calc.edit(0, u"v = [2 4]"_s));
        QCOMPARE(resultAt(calc, 1), u"[4, 16]"_s);
        QCOMPARE(resultAt(calc, 2), u"20"_s);
        QVERIFY(!calc.evaluate(u"v * v"_s));
        QCOMPARE(errorAt(calc, 5), u"The sizes do not fit, 1×2 times 1×2: use .* to multiply element by element"_s);
        // Sessions keep them, and a variable that goes leaves its value.
        QCOMPARE(calc.setVariable(u"w"_s, u"[0.5, 1]"_s), QString());
        QVERIFY(calc.evaluate(u"w + 1"_s));
        Calculator other;
        QVERIFY(other.loadSessionJson(calc.sessionJson()));
        QCOMPARE(other.environment().variable(u"w"_s), Value::vector({0.5, 1}));
        QCOMPARE(resultAt(other, 6), u"[1.5, 2]"_s);
        calc.removeVariable(u"w"_s);
        QCOMPARE(calc.history()->expressionAt(6), u"[0.5, 1] + 1"_s);
        QCOMPARE(resultAt(calc, 6), u"[1.5, 2]"_s);

        // Scripts get arrays and give them.
        ScriptEngine *script = calc.script();
        QVERIFY(script->run(u"const r = calc.eval('linspace(0, 1, 3)'); print(Array.isArray(r), r.join(' '));"
                            "calc.set('z', [1, 2, 3]); print(calc.eval('sum(z)'), calc.get('z').length,"
                            "calc.format([1, 0.5]));"
                            "plot(calc.eval('0:0.5:2'), calc.eval('(0:0.5:2).^2'))"_s));
        QVERIFY2(script->output().contains(u"true 0 0.5 1\n6 3 [1, 0.5]\n"_s), qPrintable(script->output()));
        QCOMPARE(script->figure()->current()->series().first().points.size(), 5);
        script->clearOutput();
        // Text from a script is text, and an array with it a cell.
        QVERIFY(script->run(u"calc.set('z', ['a', 1])"_s));
        QCOMPARE(calc.preview(u"z"_s), u"{\"a\", 1}"_s);
        QVERIFY(script->run(u"calc.set('z', 'abc')"_s));
        QCOMPARE(calc.preview(u"z"_s), u"\"abc\""_s);
        QVERIFY(!script->run(u"calc.set('z', [[1, 2], [3]])"_s));
        // A function a script defined goes over the elements.
        QVERIFY(script->run(u"calc.define('twice', x => 2 * x)"_s));
        QVERIFY(calc.evaluate(u"twice(1:3)"_s));
        QCOMPARE(calc.ans(), u"[2, 4, 6]"_s);
    }

    void scriptLibrary()
    {
        QTemporaryDir dir;
        ScriptLibrary library;
        library.setDirectory(dir.path());
        QCOMPARE(library.names(), QStringList());
        QCOMPARE(library.create(u"Untitled"_s), u"Untitled"_s);
        QCOMPARE(library.create(u"Untitled"_s), u"Untitled 2"_s);
        QVERIFY(library.write(u"Untitled"_s, u"print(1)"_s));
        QCOMPARE(library.read(u"Untitled"_s), u"print(1)"_s);
        QCOMPARE(library.names(), (QStringList{u"Untitled"_s, u"Untitled 2"_s}));
        QVERIFY(library.rename(u"Untitled 2"_s, u"Second"_s));
        QVERIFY(!library.rename(u"Second"_s, u"Untitled"_s));
        QCOMPARE(library.names(), (QStringList{u"Second"_s, u"Untitled"_s}));
        QVERIFY(library.remove(u"Second"_s));
        QCOMPARE(library.names(), QStringList{u"Untitled"_s});
        QCOMPARE(library.read(u"missing"_s), QString());
    }
};

QTEST_GUILESS_MAIN(TestCalculator)
#include "tst_calculator.moc"
