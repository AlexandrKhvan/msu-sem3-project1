#include "test_framework.h"

int g_tests_run = 0;
int g_tests_failed = 0;

void test_lexer_empty_and_whitespace(void);
void test_lexer_operators_and_maximal_munch(void);
void test_lexer_simple_words(void);
void test_lexer_single_quotes(void);
void test_lexer_double_quotes(void);
void test_lexer_word_concatenation(void);
void test_lexer_backslash_escaping(void);
void test_lexer_line_continuation(void);
void test_lexer_comments(void);
void test_lexer_unclosed_quotes(void);
void test_lexer_trailing_backslash(void);
void test_lexer_token_positions(void);
void test_lexer_comment_edge_cases(void);
void test_lexer_multiline_quotes(void);
void test_lexer_step_by_step_api(void);
void test_lexer_comments_after_operators(void);
void test_lexer_double_quote_special_escapes(void);

void test_parser_simple_command(void);
void test_parser_redirections_various_positions(void);
void test_parser_pipeline(void);
void test_parser_logical_operators_associativity(void);
void test_parser_precedence_pipeline_over_logical(void);
void test_parser_list_sequence_and_background(void);
void test_parser_trailing_separators(void);
void test_parser_subshell(void);
void test_parser_nested_subshell_in_pipeline(void);
void test_parser_empty_and_whitespace(void);
void test_parser_syntax_errors(void);

void test_vector_growth_and_overflow(void);
void test_string_growth(void);
void test_operator_storage_and_continuation(void);
void test_background_whole_and_or(void);
void test_parser_stream_and_incomplete(void);
void test_input_reader(void);
void test_stage0_unsupported_lexical_syntax(void);
void test_stage0_literal_words(void);
void test_stage0_contextual_syntax(void);
void test_stage0_word_metadata(void);
void test_stage0_shell_status(void);
void test_executor_child_status(void);
void test_executor_interrupted_wait(void);
void test_jobs_signal_parse(void);
void test_jobs_ast_to_string(void);
void test_jobs_background_and_wait_unit(void);
void test_jobs_id_reuse_and_cleanup(void);
void test_addon6_parser_group_and_negate(void);
void test_addon2_history_storage(void);
void test_addon5_completion(void);

int main(void) {
    TEST_SUITE_START("Lexer Tests");

    RUN_TEST(test_lexer_empty_and_whitespace);
    RUN_TEST(test_lexer_operators_and_maximal_munch);
    RUN_TEST(test_lexer_simple_words);
    RUN_TEST(test_lexer_single_quotes);
    RUN_TEST(test_lexer_double_quotes);
    RUN_TEST(test_lexer_word_concatenation);
    RUN_TEST(test_lexer_backslash_escaping);
    RUN_TEST(test_lexer_line_continuation);
    RUN_TEST(test_lexer_comments);
    RUN_TEST(test_lexer_unclosed_quotes);
    RUN_TEST(test_lexer_trailing_backslash);
    RUN_TEST(test_lexer_token_positions);
    RUN_TEST(test_lexer_comment_edge_cases);
    RUN_TEST(test_lexer_multiline_quotes);
    RUN_TEST(test_lexer_step_by_step_api);
    RUN_TEST(test_lexer_comments_after_operators);
    RUN_TEST(test_lexer_double_quote_special_escapes);

    TEST_SUITE_END();

    TEST_SUITE_START("Parser Tests");

    RUN_TEST(test_parser_simple_command);
    RUN_TEST(test_parser_redirections_various_positions);
    RUN_TEST(test_parser_pipeline);
    RUN_TEST(test_parser_logical_operators_associativity);
    RUN_TEST(test_parser_precedence_pipeline_over_logical);
    RUN_TEST(test_parser_list_sequence_and_background);
    RUN_TEST(test_parser_trailing_separators);
    RUN_TEST(test_parser_subshell);
    RUN_TEST(test_parser_nested_subshell_in_pipeline);
    RUN_TEST(test_parser_empty_and_whitespace);
    RUN_TEST(test_parser_syntax_errors);

    TEST_SUITE_END();

    TEST_SUITE_START("Refactor Tests");
    RUN_TEST(test_vector_growth_and_overflow);
    RUN_TEST(test_string_growth);
    RUN_TEST(test_operator_storage_and_continuation);
    RUN_TEST(test_background_whole_and_or);
    RUN_TEST(test_parser_stream_and_incomplete);
    RUN_TEST(test_input_reader);
    TEST_SUITE_END();
    TEST_SUITE_START("Executor preparation");
    RUN_TEST(test_stage0_unsupported_lexical_syntax);
    RUN_TEST(test_stage0_literal_words);
    RUN_TEST(test_stage0_contextual_syntax);
    RUN_TEST(test_stage0_word_metadata);
    RUN_TEST(test_stage0_shell_status);
    TEST_SUITE_END();
    TEST_SUITE_START("Executor Tests");
    RUN_TEST(test_executor_child_status);
    RUN_TEST(test_executor_interrupted_wait);
    TEST_SUITE_END();

    TEST_SUITE_START("Jobs & Signals Tests");
    RUN_TEST(test_jobs_signal_parse);
    RUN_TEST(test_jobs_ast_to_string);
    RUN_TEST(test_jobs_background_and_wait_unit);
    RUN_TEST(test_jobs_id_reuse_and_cleanup);
    TEST_SUITE_END();

    TEST_SUITE_START("Addons Tests");
    RUN_TEST(test_addon6_parser_group_and_negate);
    RUN_TEST(test_addon2_history_storage);
    RUN_TEST(test_addon5_completion);
    TEST_SUITE_END();
    return g_tests_failed == 0 ? 0 : 1;
}
