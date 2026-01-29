#include "RefactorTool.h"

#include <iostream>


// Метод run вызывается для каждого совпадения с матчем. 
// Мы проверяем тип совпадения по bind-именам и применяем рефакторинг.
void RefactorHandler::run(const MatchFinder::MatchResult &Result) {
    auto& Diag = Result.Context->getDiagnostics();
    auto& SM = *Result.SourceManager; // Получаем SourceManager для проверки isInMainFile
    
    if (const auto *dtor = Result.Nodes.getNodeAs<CXXDestructorDecl>(nVirtualDtor)) {
        // auto dtorClass = Dtor->getParent();
        auto dtorClass = dtor->getParent();
        if (dtorClass->getNumBases() == 0) {
            /// Check if the class has children and doesn't have a parent
            ///  and dtor isn't a definition that's out of the class
            if (hasDerivedClasses(dtorClass, *Result.Context) 
                && !dtor->isOutOfLine()) 
            {
                handle_nv_dtor(dtor, Diag, SM);
            }
        }
    }

    if (const auto *method = Result.Nodes.getNodeAs<CXXMethodDecl>(isoverride)) {
        /// Don't know why !method->isOutOfLine() doesn't work for out of class definition
        if (!method->hasAttr<OverrideAttr>() && !method->isOutOfLine()) {
            handle_miss_override(method, Diag, SM);
        }
    }

    if (const auto *loopVar = Result.Nodes.getNodeAs<VarDecl>(noConstRefForRange)) {
        handle_crange_for(loopVar, Diag, SM);
    }
}

void RefactorHandler::handle_nv_dtor(const CXXDestructorDecl *Dtor,
                            DiagnosticsEngine &Diag,
                            SourceManager &SM) {
    auto loc = Dtor->getBeginLoc();
    if (SM.isInSystemHeader(loc))
        return;

    Rewrite.InsertTextBefore(loc, "virtual ");
    
    // const unsigned DiagID = Diag.getCustomDiagID(
    //         DiagnosticsEngine::Remark,
    //         "Объявлен деструктор"
    //     );
    // Diag.Report(Dtor->getLocation(), DiagID);
}

void RefactorHandler::handle_miss_override(const CXXMethodDecl *Method,
                            DiagnosticsEngine &Diag,
                            SourceManager &SM) {
    auto loc = Method->getEndLoc();
    /// Need to check where is the body to avoid inserting "override" inside it
    if (auto body = Method->getBody()) {
        loc = body->getBeginLoc();
    }

    if (SM.isInSystemHeader(loc))
        return;

    Rewrite.InsertTextAfter(loc, " override ");

    // const unsigned DiagID = Diag.getCustomDiagID(
    //         DiagnosticsEngine::Remark,
    //         "Объявлен метод"
    //     );
    // Diag.Report(loc, DiagID);
}

void RefactorHandler::handle_crange_for(const VarDecl *LoopVar,
                                        DiagnosticsEngine &Diag,
                                        SourceManager &SM){
    auto loc = LoopVar->getLocation();
    if (SM.isInSystemHeader(loc))
        return;

    Rewrite.InsertTextBefore(loc, "&");
    
    // const unsigned DiagID = Diag.getCustomDiagID(
    //         DiagnosticsEngine::Remark,
    //         "Объявлена переменная"
    //     );
    // Diag.Report(loc, DiagID);
}

///
///
///

bool RefactorHandler::hasDerivedClasses(const CXXRecordDecl *Base, ASTContext &Context) {
    // Простой обход всех объявлений в переводческой единице
    for (const auto *Decl : Context.getTranslationUnitDecl()->decls()) {
        if (const auto *OtherClass = dyn_cast<CXXRecordDecl>(Decl)) {
            // Пропускаем сам базовый класс и неполные определения
            if (OtherClass == Base || !OtherClass->hasDefinition() || 
                OtherClass->isImplicit()) {
                continue;
            }
            
            // Проверяем, наследуется ли OtherClass от Base
            if (OtherClass->isDerivedFrom(Base)) {
                return true;
            }
        }
    }
    return false;
}

///
///
///

auto NvDtorMatcher()
{
    return cxxDestructorDecl(
        unless(isVirtualAsWritten()),  // Не виртуальный (по написанному)
        unless(isImplicit())           // Не неявный
    ).bind(nVirtualDtor);
}

auto NoOverrideMatcher()
{
    //todo: замените код ниже, на свою реализацию, необходимо реализовать матчеры для поиска методов без override
    return cxxMethodDecl(
        isOverride(),
        unless(cxxDestructorDecl()),
        unless(isFinal())
    ).bind(isoverride);
}

auto NoRefConstVarInRangeLoopMatcher()
{
    return cxxForRangeStmt(
        hasLoopVariable(varDecl(
            hasType(isConstQualified())
        ).bind(noConstRefForRange))
    );
}

///
///
///

// Конструктор принимает Rewriter для изменения кода.
ComplexConsumer::ComplexConsumer(Rewriter &Rewrite) : Handler(Rewrite) {
    // Создаем MatchFinder и добавляем матчеры.
    Finder.addMatcher(NvDtorMatcher(), &Handler);
    Finder.addMatcher(NoOverrideMatcher(), &Handler);
    Finder.addMatcher(NoRefConstVarInRangeLoopMatcher(), &Handler);
}

// Метод HandleTranslationUnit вызывается для каждого файла.
void ComplexConsumer::HandleTranslationUnit(ASTContext &Context) {
    Finder.matchAST(Context);
}

///
///
///

std::unique_ptr<ASTConsumer> CodeRefactorAction::CreateASTConsumer(CompilerInstance &CI,
                                                StringRef file) {
    RewriterForCodeRefactor.setSourceMgr(CI.getSourceManager(), CI.getLangOpts());
    return std::make_unique<ComplexConsumer>(RewriterForCodeRefactor);
}

bool CodeRefactorAction::BeginSourceFileAction(CompilerInstance &CI) {
    // Инициализируем Rewriter для рефакторинга.
    RewriterForCodeRefactor.setSourceMgr(CI.getSourceManager(),
                                        CI.getLangOpts());
    return true;  // Возвращаем true, чтобы продолжить обработку файла.
}

void CodeRefactorAction::EndSourceFileAction() {
    // Применяем изменения в файле.
    if (RewriterForCodeRefactor.overwriteChangedFiles()) {
        llvm::errs() << "Error applying changes to files.\n";
    }
}

///
///
///

// int main(int argc, const char **argv) {
//     // Парсер опций: Обрабатывает флаги командной строки, компиляционные базы данных.
//     auto ExpectedParser = CommonOptionsParser::create(argc, argv, ToolCategory);
//     if (!ExpectedParser) {
//         llvm::errs() << ExpectedParser.takeError();
//         return 1;
//     }
//     CommonOptionsParser &OptionsParser = ExpectedParser.get();
//     // Создаем ClangTool
//     ClangTool Tool(OptionsParser.getCompilations(), OptionsParser.getSourcePathList());
//     // Запускаем RefactorAction.
//     return Tool.run(newFrontendActionFactory<CodeRefactorAction>().get());
// }