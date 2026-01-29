#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/Frontend/FrontendActions.h"
#include "clang/Tooling/CommonOptionsParser.h"
#include "clang/Tooling/Tooling.h"
#include "clang/Tooling/Refactoring.h"
#include "clang/Rewrite/Core/Rewriter.h"
#include "llvm/Support/CommandLine.h"

#include <RefactorTool.h>

#include <clang/AST/DeclCXX.h>
#include <gtest/gtest.h>
#include <iostream>
#include <memory>
#include <ranges>

using namespace clang;
using namespace clang::ast_matchers;
using namespace clang::tooling;

///
///
///

class SimpleCallback : public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    SimpleCallback(clang::Rewriter &R) : Rewrite(R) {}
    
    void run(const clang::ast_matchers::MatchFinder::MatchResult &Result) override {
        if (const auto *Var = Result.Nodes.getNodeAs<clang::VarDecl>("var")) {
            std::cout << "Found variable: " << Var->getNameAsString() << std::endl;
            
            auto loc = Var->getBeginLoc();
            if (loc.isValid()) {
                std::cout << "Inserting '/* test */' before variable" << std::endl;
                bool success = Rewrite.InsertText(loc, "virtual ", true, true);
                std::cout << "InsertText success: " << success << std::endl;
            }
        }
    }
    private:
    clang::Rewriter &Rewrite;
};

///
///
///

class TaskDispatcherTestGroup : public testing::Test {
protected:

    template <typename M>
    std::string refactor(const char *code, internal::Matcher<M> &matcher) {
        auto ast = buildASTFromCode(code);
        auto &context = ast->getASTContext();
        auto &SM = context.getSourceManager();
        auto &LO = context.getLangOpts();

        clang::Rewriter rewriter(SM, LO);

        RefactorHandler callback(rewriter);
        clang::ast_matchers::MatchFinder finder;
        finder.addMatcher(matcher, &callback);
        finder.matchAST(context);

        std::string result;
        llvm::raw_string_ostream stream(result);
        rewriter.getEditBuffer(SM.getMainFileID()).write(stream);

        return result;
    }

    std::vector<std::string_view> extractWords(std::string &str) {
        return str
            | std::views::split(' ')
            | std::views::transform([](auto &&range) {
                return std::string_view(range.begin(), range.end());
            })
            | std::views::filter([](std::string_view s) {
                return !s.empty();
            })
            | std::ranges::to<std::vector>();
    }

protected:
    std::unique_ptr<ASTUnit> ast;
};

///
///
///

TEST_F(TaskDispatcherTestGroup, NoVirtualDtor) {
    const char* code = R"cpp(
        class A {
        public:
            ~A() {}                 /// 1.Ok            
        };

        class B : public A {
        public:
            ~B() {}                 /// 2.No
        };

        class D {
        public:
            virtual ~D() {}         /// 3.No
        };

        class T : public D {
        public:
            virtual void foo() {}   /// 4.No
        };

        class H : public T {};      /// 5.No

        class J {
            virtual void foo() {}
            ~J() {}                 /// 6.No
        };

        class K {
            virtual void foo() {}
            ~K() {}                 /// 7.Ok
        };

        class KK : K {};            /// 8.No

    )cpp";
    std::string codeStr = code;
    
    auto nonVirtualDtorMatcher = cxxDestructorDecl(
        unless(isVirtualAsWritten()),
        unless(isImplicit())          
    ).bind(nVirtualDtor);

    auto wordsBeforeRefactor = extractWords(codeStr);

    auto result = refactor(code, nonVirtualDtorMatcher);
    auto wordsAfterRefactor = extractWords(result);

    EXPECT_EQ(wordsBeforeRefactor.size() + 2, wordsAfterRefactor.size());
    /// Look for the word "virtual" before "~"

    auto getVDtorNumber = [](std::vector<std::string_view> words){
        std::size_t counter = 0;
        
        for (std::size_t i = 0; i < words.size() - 1; ++i) {
            auto t = words[i];
            auto k = words[i + 1];

            if ((words[i] == "virtual") && (words[i + 1][0] == '~')) {
                counter++;
            }
        }

        return counter;
    };
    
    EXPECT_EQ(getVDtorNumber(wordsBeforeRefactor) + 2, getVDtorNumber(wordsAfterRefactor) );
}

TEST_F(TaskDispatcherTestGroup, NonVirtualDefinitionDeclaration) {
    const char* code = R"cpp(
        class A {
        public:
            ~A();                 /// 1.Ok            
        };

        class B : public A {};

        A::~A() {}                /// 2.No

    )cpp";
    std::string codeStr = code;
    
    auto nonVirtualDtorMatcher = cxxDestructorDecl(
        unless(isVirtualAsWritten()),
        unless(isImplicit())          
    ).bind(nVirtualDtor);

    auto wordsBeforeRefactor = extractWords(codeStr);

    auto result = refactor(code, nonVirtualDtorMatcher);
    auto wordsAfterRefactor = extractWords(result);

    EXPECT_EQ(wordsBeforeRefactor.size() + 1, wordsAfterRefactor.size());
    auto getVDtorNumber = [](std::vector<std::string_view> words){
        std::size_t counter = 0;
        
        for (std::size_t i = 0; i < words.size() - 1; ++i) {
            if ((words[i] == "virtual") && (words[i + 1][0] == '~')) {
                counter++;
            }
        }

        return counter;
    };

    
    EXPECT_EQ(getVDtorNumber(wordsBeforeRefactor) + 1, getVDtorNumber(wordsAfterRefactor) );
}

///
///
///

TEST_F(TaskDispatcherTestGroup, Override) {
    const char* code = R"cpp(
        class A {
        public:
            virtual void virtualFoo() {}
            virtual void pureVirtualFoo() = 0;
            void nonVirtualFoo() {}
            ~A();                  
        };

        class B : public A {
            void pureVirtualFoo() {}                        /// 1.Ok
            virtual void virtualFoo() {}                    /// 2.Ok
        };

        class C : public B {
            virtual void virtualFoo() override {}           /// 3.No
            void pureVirtualFoo() final {}                  /// 4.No
            void nonVirtualFoo() {}                         /// 5.No
            ~C();                                           /// 6.No
        };

    )cpp";
    std::string codeStr = code;
    
    auto isOverrideMethodMatcher = cxxMethodDecl(
        isOverride(),
        unless(cxxDestructorDecl()),
        unless(isFinal())
    ).bind(isoverride);

    auto wordsBeforeRefactor = extractWords(codeStr);

    auto result = refactor(code, isOverrideMethodMatcher);
    auto wordsAfterRefactor = extractWords(result);
    
    EXPECT_EQ(wordsBeforeRefactor.size() + 2, wordsAfterRefactor.size());

    auto overrideWords = std::ranges::count(wordsAfterRefactor, std::string {"override"});
    EXPECT_EQ(3, overrideWords);
}

/// Don't know why !method->isOutOfLine() in Handler
///  doesn't work for out of class definition. It always
///  shows the location of the out of line method

// TEST_F(TaskDispatcherTestGroup, OverrideDefinition) {
//     const char* code = R"cpp(
//         class A {
//         public:
//             virtual void virtualFoo() {}
//             virtual void pureVirtualFoo() = 0;
//         };

//         class B : public A {
//             virtual void pureVirtualFoo();                  /// 1.Ok
//             void virtualFoo();                              /// 2.Ok
//         };

//         void B::pureVirtualFoo() {
//         }
        
//     )cpp";
//     std::string codeStr = code;
    
//     auto isOverrideMethodMatcher = cxxMethodDecl(
//         isOverride(),
//         unless(cxxDestructorDecl()),
//         unless(isFinal()),
//     ).bind(isoverride);

//     auto result = refactor(code, isOverrideMethodMatcher);
//     auto wordsAfterRefactor = extractWords(result);

    // for (auto &w : wordsAfterRefactor) {
    //     std::cout << w << std::endl;
    // }
// }

///
///
///

TEST_F(TaskDispatcherTestGroup, NonConstRefForRange) {
    const char* code = R"cpp(
        #include <vector>

        int main() {
            std::vector<int> vec = {0,1,2};

            for (const auto x : vec) {}     /// 1.Ok

            for (const auto &x : vec) {}    /// 2.No

            for (const int x : vec) {}      /// 3.Ok
            
            for (const std::vector<int>::value_type x : vec) {}  /// 4.Ok
            
            for (const decltype(vec)::value_type x : vec) { }  /// 5.Ok
            
            return 0;
        } 
    )cpp";
    std::string codeStr = code;
    
    auto noConstRefForRangeMatcher = cxxForRangeStmt(
        hasLoopVariable(varDecl(
            hasType(isConstQualified())
        ).bind(noConstRefForRange))
    );

    auto beforeRefactor = std::ranges::count(codeStr, '&');

    auto result = refactor(code, noConstRefForRangeMatcher);
    auto wordsAfterRefactor = extractWords(result);

    auto afterRefactor = std::ranges::count(
        std::ranges::join_view(wordsAfterRefactor), 
        '&'
    ); 
    
    EXPECT_EQ(beforeRefactor + 4, afterRefactor);
}

TEST_F(TaskDispatcherTestGroup, NonConstRefForRangeInnerLoops) {
    const char* code = R"cpp(
        #include <vector>

        int main() {
            std::vector<int> vec = {0,1,2};

            for (const auto x : vec) {                          /// 1.Ok
                for (const int &x2 : vec) {                     /// 2.No
                    for (const decltype(vec)::value_type x3 : vec) {    /// 3.Ok
                    }
                }
            }

            return 0;
        } 
    )cpp";
    std::string codeStr = code;
    
    auto noConstRefForRangeMatcher = cxxForRangeStmt(
        hasLoopVariable(varDecl(
            hasType(isConstQualified())
        ).bind(noConstRefForRange))
    );

    auto beforeRefactor = std::ranges::count(codeStr, '&');

    auto result = refactor(code, noConstRefForRangeMatcher);
    auto wordsAfterRefactor = extractWords(result);

    auto afterRefactor = std::ranges::count(
        std::ranges::join_view(wordsAfterRefactor), 
        '&'
    ); 
    
    EXPECT_EQ(beforeRefactor + 2, afterRefactor);
}
