# frozen_string_literal: true

source "https://rubygems.org"

gemspec

gem "jruby-openssl" if defined? JRUBY_VERSION

group :maintenance, optional: true do
  unless defined? JRUBY_VERSION
    gem "bake"
    gem "bake-gem"
    gem "bake-modernize"

    # Bundler resolves optional groups on every Ruby, and this requires Ruby 3.3:
    # Temporary, until this is released: https://github.com/socketry/bake-gem-github/pull/41
    gem "bake-gem-github", git: "https://github.com/socketry/bake-gem-github", branch: "platform-gems" if RUBY_VERSION >= "3.3"
  end

  gem "rake"
end

group :development, :test do
  gem "rake-compiler", "~> 1.2", require: false
  gem "rspec", "~> 3.7", require: false
  gem "rubocop", require: false
end
