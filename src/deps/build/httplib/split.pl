#!/usr/bin/env perl
# Делит httplib.h на объявления (httplib.h) и реализацию (httplib.cc).
# Повторяет split.py из cpp-httplib, чтобы сборке не требовался Python.
#
# Использование: perl split.pl <путь к httplib.h> <существующий каталог вывода>

use strict;
use warnings;

my ($input, $output_dir) = @ARGV;
die "usage: split.pl <httplib.h> <output dir>\n" unless defined $output_dir;

# Блоки реализации в httplib.h заключены между такими строками.
my $border = '// ' . ('-' x 76);

open my $in, '<:raw', $input or die "$input: $!\n";
open my $header, '>:raw', "$output_dir/httplib.h" or die "$output_dir/httplib.h: $!\n";
open my $source, '>:raw', "$output_dir/httplib.cc" or die "$output_dir/httplib.cc: $!\n";

print {$source} qq(#include "httplib.h"\nnamespace httplib {\n);

my $borders = 0;
while (my $line = <$in>) {
    if (index($line, $border) >= 0) {
        ++$borders;
    } elsif ($borders % 2) {
        $line =~ s/inline //g;
        print {$source} $line;
    } else {
        print {$header} $line;
    }
}

print {$source} "} // namespace httplib\n";

# Без парных маркеров разделение неверно (например, изменился формат upstream).
die "$input: маркеры реализации не найдены или непарны\n" if !$borders || $borders % 2;

close $header or die "$output_dir/httplib.h: $!\n";
close $source or die "$output_dir/httplib.cc: $!\n";
